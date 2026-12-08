using System;
using System.Collections.Specialized;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace ConsoleAsService
{
    public static class SuspendedProcessLauncher
    {
        private const uint CREATE_NEW_CONSOLE = 0x00000010;
        private const uint CREATE_SUSPENDED = 0x00000004;
        private const uint CREATE_NO_WINDOW = 0x08000000;
        private const uint CREATE_UNICODE_ENVIRONMENT = 0x00000400;
        private const int STARTF_USESTDHANDLES = 0x00000100;
        private const int HANDLE_FLAG_INHERIT = 0x00000001;

        [StructLayout(LayoutKind.Sequential)]
        private struct SECURITY_ATTRIBUTES
        {
            public int nLength;
            public IntPtr lpSecurityDescriptor;
            public bool bInheritHandle;
        }

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct STARTUPINFO
        {
            public int cb;
            public string lpReserved;
            public string lpDesktop;
            public string lpTitle;
            public int dwX;
            public int dwY;
            public int dwXSize;
            public int dwYSize;
            public int dwXCountChars;
            public int dwYCountChars;
            public int dwFillAttribute;
            public int dwFlags;
            public short wShowWindow;
            public short cbReserved2;
            public IntPtr lpReserved2;
            public IntPtr hStdInput;
            public IntPtr hStdOutput;
            public IntPtr hStdError;
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct PROCESS_INFORMATION
        {
            public IntPtr hProcess;
            public IntPtr hThread;
            public uint dwProcessId;
            public uint dwThreadId;
        }

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool CreatePipe(
            out SafeFileHandle hReadPipe,
            out SafeFileHandle hWritePipe,
            ref SECURITY_ATTRIBUTES lpPipeAttributes,
            int nSize);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool SetHandleInformation(
            SafeFileHandle hObject,
            int dwMask,
            int dwFlags);

        [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        private static extern bool CreateProcess(
            string lpApplicationName,
            string lpCommandLine,
            IntPtr lpProcessAttributes,
            IntPtr lpThreadAttributes,
            bool bInheritHandles,
            uint dwCreationFlags,
            IntPtr lpEnvironment,
            string lpCurrentDirectory,
            ref STARTUPINFO lpStartupInfo,
            out PROCESS_INFORMATION lpProcessInformation);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern uint ResumeThread(IntPtr hThread);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool CloseHandle(IntPtr hObject);

        public static (Process Process, IntPtr ThreadHandle) StartSuspendedConsoled(ProcessStartInfo startInfo)
        {
            var si = new STARTUPINFO
            {
                cb = Marshal.SizeOf<STARTUPINFO>()
                // Не ставим STARTF_USESTDHANDLES — процесс сам привяжется к новой консоли
            };

            string cmdLine = string.IsNullOrWhiteSpace(startInfo.Arguments)
                ? $"\"{startInfo.FileName}\""
                : $"\"{startInfo.FileName}\" {startInfo.Arguments}";

            uint flags = CREATE_SUSPENDED | CREATE_NEW_CONSOLE | CREATE_UNICODE_ENVIRONMENT;
            IntPtr envPtr = BuildEnvironmentBlock(startInfo.EnvironmentVariables);

            try
            {
                bool created = CreateProcess(
                    null,
                    cmdLine,
                    IntPtr.Zero,
                    IntPtr.Zero,
                    false, // Наследование хендлов не требуется
                    flags,
                    envPtr,
                    startInfo.WorkingDirectory,
                    ref si,
                    out PROCESS_INFORMATION pi);

                if (!created)
                    throw new Win32Exception(Marshal.GetLastWin32Error());

                CloseHandle(pi.hProcess);
                Process proc = Process.GetProcessById((int)pi.dwProcessId);

                return (proc, pi.hThread);
            }
            finally
            {
                if (envPtr != IntPtr.Zero)
                    Marshal.FreeHGlobal(envPtr);
            }
        }

        public static (Process Process, IntPtr ThreadHandle, StreamReader StdOut, StreamReader StdErr) StartSuspended(ProcessStartInfo startInfo)
        {
            var sa = new SECURITY_ATTRIBUTES
            {
                nLength = Marshal.SizeOf<SECURITY_ATTRIBUTES>(),
                bInheritHandle = true
            };

            // Создаём pipes для перехвата вывода
            if (!CreatePipe(out SafeFileHandle stdOutRead, out SafeFileHandle stdOutWrite, ref sa, 0))
                throw new Win32Exception(Marshal.GetLastWin32Error());

            if (!CreatePipe(out SafeFileHandle stdErrRead, out SafeFileHandle stdErrWrite, ref sa, 0))
            {
                stdOutRead.Dispose();
                stdOutWrite.Dispose();
                throw new Win32Exception(Marshal.GetLastWin32Error());
            }

            // Запрещаем наследование читающих концов pipes дочерним процессом (иначе EOF никогда не наступит)
            SetHandleInformation(stdOutRead, HANDLE_FLAG_INHERIT, 0);
            SetHandleInformation(stdErrRead, HANDLE_FLAG_INHERIT, 0);

            var si = new STARTUPINFO
            {
                cb = Marshal.SizeOf<STARTUPINFO>(),
                dwFlags = STARTF_USESTDHANDLES,
                hStdOutput = stdOutWrite.DangerousGetHandle(),
                hStdError = stdErrWrite.DangerousGetHandle(),
                hStdInput = IntPtr.Zero
            };

            string cmdLine = string.IsNullOrWhiteSpace(startInfo.Arguments)
                ? $"\"{startInfo.FileName}\""
                : $"\"{startInfo.FileName}\" {startInfo.Arguments}";

            uint flags = CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT;
            if (startInfo.CreateNoWindow)
                flags |= CREATE_NO_WINDOW;

            IntPtr envPtr = BuildEnvironmentBlock(startInfo.EnvironmentVariables);

            try
            {
                bool created = CreateProcess(
                    null,
                    cmdLine,
                    IntPtr.Zero,
                    IntPtr.Zero,
                    true, // bInheritHandles = true для передачи pipes
                    flags,
                    envPtr,
                    startInfo.WorkingDirectory,
                    ref si,
                    out PROCESS_INFORMATION pi);

                // Закрываем записывающие концы в родительском процессе сразу после CreateProcess
                stdOutWrite.Dispose();
                stdErrWrite.Dispose();

                if (!created)
                {
                    stdOutRead.Dispose();
                    stdErrRead.Dispose();
                    throw new Win32Exception(Marshal.GetLastWin32Error());
                }

                // Закрываем первичный hProcess, так как Process.GetProcessById откроет свой управляемый хендл
                CloseHandle(pi.hProcess);

                Process proc = Process.GetProcessById((int)pi.dwProcessId);
                Encoding encoding = startInfo.StandardOutputEncoding ?? Encoding.UTF8;

                var outReader = new StreamReader(new FileStream(stdOutRead, FileAccess.Read), encoding);
                var errReader = new StreamReader(new FileStream(stdErrRead, FileAccess.Read), encoding);

                return (proc, pi.hThread, outReader, errReader);
            }
            finally
            {
                if (envPtr != IntPtr.Zero)
                    Marshal.FreeHGlobal(envPtr);
            }
        }

        public static void ResumeAndCloseThread(IntPtr threadHandle)
        {
            if (threadHandle != IntPtr.Zero)
            {
                ResumeThread(threadHandle);
                CloseHandle(threadHandle);
            }
        }

        private static IntPtr BuildEnvironmentBlock(StringDictionary env)
        {
            var sb = new StringBuilder();
            foreach (string key in env.Keys)
            {
                sb.Append(key).Append('=').Append(env[key]).Append('\0');
            }
            sb.Append('\0');

            byte[] bytes = Encoding.Unicode.GetBytes(sb.ToString());
            IntPtr ptr = Marshal.AllocHGlobal(bytes.Length);
            Marshal.Copy(bytes, 0, ptr, bytes.Length);
            return ptr;
        }
    }
}