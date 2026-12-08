using System;
using System.IO;
using System.Linq;
using System.Text;
using System.Collections.Generic;
using System.ServiceProcess;
using System.Runtime.InteropServices;
using System.ComponentModel;
using System.Collections;
using System.Configuration.Install;
using System.Diagnostics;
using System.Reflection;
using System.Threading;
using Microsoft.Win32;
using Microsoft.Win32.SafeHandles;
using System.Threading.Tasks;

namespace ConsoleAsService
{
    public static class ConsoleHelper
    {
        [DllImport("kernel32.dll", SetLastError = true)]
        [return: MarshalAs(UnmanagedType.Bool)]
        private static extern bool AllocConsole();

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool SetStdHandle(int nStdHandle, IntPtr hHandle);

        [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Auto)]
        private static extern IntPtr CreateFile(string lpFileName, uint dwDesiredAccess, uint dwShareMode,
            IntPtr lpSecurityAttributes, uint dwCreationDisposition, uint dwFlagsAndAttributes, IntPtr hTemplateFile);

        private const int STD_OUTPUT_HANDLE = -11;
        private const int STD_ERROR_HANDLE = -12;
        private const uint GENERIC_WRITE = 0x40000000;
        private const uint GENERIC_READ = 0x80000000;
        private const uint FILE_SHARE_WRITE = 0x00000002;
        private const uint OPEN_EXISTING = 3;

        public static void InitializeConsole()
        {
            if (AllocConsole())
            {
                IntPtr stdOutHandle = CreateFile("CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_WRITE, IntPtr.Zero, OPEN_EXISTING, 0, IntPtr.Zero);

                SetStdHandle(STD_OUTPUT_HANDLE, stdOutHandle);
                SetStdHandle(STD_ERROR_HANDLE, stdOutHandle);

                SafeFileHandle safeFileHandle = new SafeFileHandle(stdOutHandle, false);
                FileStream fileStream = new FileStream(safeFileHandle, FileAccess.Write);
                StreamWriter writer = new StreamWriter(fileStream, Encoding.UTF8) { AutoFlush = true };

                Console.SetOut(writer);
                Console.SetError(writer);

                Console.OutputEncoding = Encoding.UTF8;
                Console.InputEncoding = Encoding.UTF8;
            }
        }
    }

    public static class StopSignals
    {
        // StopMethod bits (NSSM-like AppStopMethodSkip)
        public const int MethodWindowClose = 1;   // WM_CLOSE to the process main window(s)
        public const int MethodControlBreak = 2;  // GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT) / CTRL_C_EVENT
        public const int MethodTerminate = 4;     // TerminateProcess
        public const int MethodKillTree = 8;      // taskkill /T /F

        private const uint WM_CLOSE = 0x0010;
        private const uint SMTO_ABORTIFHUNG = 0x0002;

        [DllImport("user32.dll", SetLastError = true)]
        private static extern bool EnumWindows(EnumWindowsProc lpEnumFunc, IntPtr lParam);
        private delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);
        [DllImport("user32.dll", SetLastError = true)]
        private static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint lpdwProcessId);
        [DllImport("user32.dll", SetLastError = true, CharSet = CharSet.Auto)]
        private static extern IntPtr SendMessageTimeout(IntPtr hWnd, uint Msg, IntPtr wParam, IntPtr lParam, uint fuFlags, uint uTimeout, out IntPtr lpdwResult);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool AttachConsole(uint dwProcessId);
        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool FreeConsole();
        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool GenerateConsoleCtrlEvent(uint dwCtrlEvent, uint dwProcessGroupId);
        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool SetConsoleCtrlHandler(IntPtr handlerRoutine, bool add);

        private const uint CTRL_C_EVENT = 0;
        private const uint CTRL_BREAK_EVENT = 1;

        public static bool SendWindowClose(int pid)
        {
            bool any = false;
            EnumWindows((hWnd, lParam) =>
            {
                uint winPid;
                if (GetWindowThreadProcessId(hWnd, out winPid) == 0 || winPid != (uint)pid)
                    return true; // continue
                IntPtr result;
                SendMessageTimeout(hWnd, WM_CLOSE, IntPtr.Zero, IntPtr.Zero, SMTO_ABORTIFHUNG, 3000, out result);
                any = true;
                return true;
            }, IntPtr.Zero);
            return any;
        }

        /// <summary>
        /// Sends Ctrl+C / Ctrl+Break to the target process console group. Must run on its
        /// own thread: GenerateConsoleCtrlEvent blocks the calling console handler.
        /// Returns true if the event was generated (not proof the app exited).
        /// </summary>
        public static bool SendControlBreak(int pid, bool breakEvent = true)
        {
            bool ok = false;
            Exception threadError = null;
            Thread t = new Thread(() =>
            {
                try
                {
                    if (!AttachConsole((uint)pid))
                    {
                        threadError = new Exception("AttachConsole failed, Win32 error " + Marshal.GetLastWin32Error());
                        return;
                    }
                    try
                    {
                        SetConsoleCtrlHandler(IntPtr.Zero, true); // ignore own handler so the process gets it
                        ok = GenerateConsoleCtrlEvent(breakEvent ? CTRL_BREAK_EVENT : CTRL_C_EVENT, 0);
                        Thread.Sleep(200);
                    }
                    finally
                    {
                        FreeConsole();
                    }
                }
                catch (Exception ex)
                {
                    threadError = ex;
                }
            });
            t.IsBackground = true;
            t.Start();
            t.Join(3000);
            if (threadError != null)
                WriteLogDebug("SendControlBreak: " + threadError.Message);
            return ok;
        }

        private static void WriteLogDebug(string msg)
        {
            try { System.Diagnostics.Trace.WriteLine(msg); } catch { }
        }

        /// <summary>Send CTRL_BREAK, falling back to CTRL_C if the process is a console app.</summary>
        public static bool SendBreakOrControlC(int pid) => SendControlBreak(pid, false) || SendControlBreak(pid, true);

        /// <summary>Human-readable list of stop methods enabled in the given mask.</summary>
        public static string DescribeMethods(int mask)
        {
            List<string> parts = new List<string>();
            if ((mask & MethodWindowClose) != 0) parts.Add("WM_CLOSE");
            if ((mask & MethodControlBreak) != 0) parts.Add("Ctrl+Break");
            if ((mask & MethodTerminate) != 0) parts.Add("Terminate");
            if ((mask & MethodKillTree) != 0) parts.Add("KillTree");
            return parts.Count == 0 ? "none" : string.Join(", ", parts);
        }
    }

    public class ConsoleMenu
    {
        private readonly string _title;
        private readonly List<string> _items;
        private int _selectedIndex;

        public ConsoleColor SelectedForeground { get; set; } = ConsoleColor.Black;
        public ConsoleColor SelectedBackground { get; set; } = ConsoleColor.White;
        public ConsoleColor NormalForeground { get; set; } = ConsoleColor.Gray;
        public ConsoleColor TitleForeground { get; set; } = ConsoleColor.Cyan;
        public Func<string, ConsoleColor?> ItemColor { get; set; } = null;
        public int CursorLeft { get; set; } = 0;
        public int CursorTop { get; set; } = 0;
        public int MenuWidth { get; set; } = 80;
        public bool SolidTitle { get; set; } = false;

        public ConsoleMenu(string title, IEnumerable<string> items)
        {
            _title = title ?? string.Empty;
            _items = new List<string>(items ?? throw new ArgumentNullException(nameof(items)));

            if (_items.Count == 0 || _items.All(IsSeparator))
                throw new ArgumentException("Menu must contain at least one active item.", nameof(items));

            if (IsSeparator(_items[0]))
            {
                _selectedIndex = -1;
                MoveSelection(1);
            }
        }

        public int Show(int left = -1, int top = -1)
        {
            if (left >= 0) CursorLeft = left;
            if (top >= 0) CursorTop = top;

            bool previousCursorVisible = Console.CursorVisible;
            Console.CursorVisible = false;

            try
            {
                while (true)
                {
                    Draw();
                    ConsoleKeyInfo keyInfo = Console.ReadKey(intercept: true);

                    switch (keyInfo.Key)
                    {
                        case ConsoleKey.UpArrow:
                        case ConsoleKey.W:
                            MoveSelection(-1);
                            break;

                        case ConsoleKey.DownArrow:
                        case ConsoleKey.S:
                            MoveSelection(1);
                            break;

                        case ConsoleKey.Enter:
                            if (!IsSeparator(_items[_selectedIndex]))
                                return _selectedIndex;
                            break;

                        case ConsoleKey.Escape:
                            return -1;
                    }
                }
            }
            finally
            {
                Console.CursorVisible = previousCursorVisible;
                Console.ResetColor();
            }
        }

        private bool IsSeparator(string item) => string.IsNullOrWhiteSpace(item) || item == "-";

        private void MoveSelection(int step)
        {
            int attempts = 0;
            do
            {
                _selectedIndex = (_selectedIndex + step + _items.Count) % _items.Count;
                attempts++;
            }
            while (IsSeparator(_items[_selectedIndex]) && attempts < _items.Count);
        }

        public string GetLineWidthed(string line, char symbol = '─', char? startSymbol = '─', char? endSymbol = '─', int align = 0)
        {
            string title = line;
            int leftPadTitle = (MenuWidth - title.Length) / 2;

            if (align < 0)
                return (startSymbol.HasValue ? startSymbol.Value.ToString() : "") + title.PadRight(MenuWidth, symbol) + (endSymbol.HasValue ? endSymbol.Value.ToString() : "");
            else if (align > 0)
                return (startSymbol.HasValue ? startSymbol.Value.ToString() : "") + title.PadLeft(MenuWidth, symbol) + (endSymbol.HasValue ? endSymbol.Value.ToString() : "");
            else
                return (startSymbol.HasValue ? startSymbol.Value.ToString() : "") + title.PadLeft(leftPadTitle + title.Length, symbol).PadRight(MenuWidth, symbol) + (endSymbol.HasValue ? endSymbol.Value.ToString() : "");
        }

        /// <summary>
        /// Печатает строку внутри рамки шириной MenuWidth, перенося длинные строки
        /// на несколько строк, чтобы текст не выходил за правую границу таблицы.
        /// Ведущий отступ первой строки сохраняется.
        /// </summary>
        public void WriteBoxLine(string line, char startSymbol = '│')
        {
            int bodyWidth = Math.Max(4, MenuWidth - 2); // внутренняя ширина между рамками
            if (line.Length <= bodyWidth)
            {
                Console.WriteLine(GetLineWidthed(line, ' ', startSymbol, '│', -1));
                return;
            }

            // Сохраняем отступ первой строки (ведущие пробелы) отдельно.
            int indentLen = line.Length - line.TrimStart(' ').Length;
            string indent = line.Substring(0, indentLen);
            string rest = line.Substring(indentLen);

            string[] words = rest.Split(' ');
            string current = "";
            bool first = true;
            int capacity = bodyWidth - indent.Length; // первая строка уже содержит отступ

            foreach (string w in words)
            {
                string probe = current.Length == 0 ? w : current + " " + w;
                if (probe.Length <= capacity || current.Length == 0)
                {
                    current = probe;
                }
                else
                {
                    Console.WriteLine(GetLineWidthed((first ? indent + current : current), ' ', startSymbol, '│', -1));
                    current = w;
                    first = false;
                    capacity = bodyWidth;
                }
            }
            if (current.Length > 0)
                Console.WriteLine(GetLineWidthed((first ? indent + current : current), ' ', startSymbol, '│', -1));
        }

        private void Draw()
        {
            Console.SetCursorPosition(CursorLeft, CursorTop);

            if (!string.IsNullOrWhiteSpace(_title))
            {
                Console.ForegroundColor = TitleForeground;
                if (SolidTitle)
                {
                    Console.WriteLine(GetLineWidthed("", '═', '╔', '╗'));
                    Console.WriteLine(GetLineWidthed($" {_title} ", '═', '╠', '╣'));
                    Console.WriteLine(GetLineWidthed("", '═', '╠', '╣'));
                }
                else
                {
                    Console.WriteLine(GetLineWidthed($" {_title} ", '═', '╔', '╗'));
                }
            }
            else
            {
                Console.ForegroundColor = TitleForeground;
                Console.WriteLine(GetLineWidthed("", '═', '╔', '╗'));
            }

            for (int i = 0; i < _items.Count; i++)
            {
                string rawItem = _items[i];

                if (rawItem == "-")
                {
                    Console.ForegroundColor = TitleForeground;
                    Console.WriteLine(GetLineWidthed("", '─', '╟', '╢'));
                    Console.ResetColor();
                    continue;
                }

                if (string.IsNullOrWhiteSpace(rawItem))
                {
                    Console.ForegroundColor = TitleForeground;
                    Console.WriteLine(GetLineWidthed("", ' ', '║', '║'));
                    Console.ResetColor();
                    continue;
                }

                if (i == _selectedIndex)
                {
                    Console.ForegroundColor = TitleForeground;
                    Console.Write("║");
                    Console.ForegroundColor = SelectedForeground;
                    Console.BackgroundColor = SelectedBackground;
                    Console.Write(GetLineWidthed($" > {rawItem} < ", ' ', null, null, -1));
                    Console.ResetColor();
                    Console.ForegroundColor = TitleForeground;
                    Console.WriteLine("║");
                }
                else
                {
                    Console.ForegroundColor = TitleForeground;
                    Console.Write("║");
                    Console.ForegroundColor = ItemColor != null && ItemColor(rawItem).HasValue ? ItemColor(rawItem).Value : NormalForeground;
                    Console.Write(GetLineWidthed($"   {rawItem}   ", ' ', null, null, -1));
                    Console.ForegroundColor = TitleForeground;
                    Console.WriteLine("║");
                }

                Console.ResetColor();
            }

            Console.ForegroundColor = TitleForeground;
            Console.WriteLine(GetLineWidthed(" github.com/dkxce ", '═', '╚', '╝', 1));
            Console.ResetColor();
        }
    }

    public partial class ServiceLauncher : ServiceBase
    {
        private bool run = false;
        private Thread thread = null;
        private ServiceItem serviceItem = null;

        public ServiceLauncher(ServiceItem item)
        {
            serviceItem = item;
            this.ServiceName = item?.SystemName ?? "ConsoleAsService";
        }

        protected override void OnStart(string[] args)
        {
            run = true;
            thread = new Thread(new ThreadStart(Loop));
            thread.Start();
        }

        protected override void OnStop()
        {
            run = false;
            ServiceManager.StopProcess(serviceItem);   // graceful: wait StopWaitMs, then kill (optionally tree)
            LogWriter.CloseLog();
            thread.Abort();
        }

        private void Loop()
        {
            int tries = 0;
            bool first = true;
            while (run)
            {
                int delay = getItem(_ => _.RestartDelayMs);
                if (!first && delay > 0 && run)
                    Thread.Sleep(delay);
                first = false;

                int exitCode = ServiceManager.RunConsole(serviceItem, first, serviceItem?.NetHook?.Enabled ?? false);
                if (!run) break;

                if (exitCode == 0) tries = 0;
                else tries++;

                int maxTries = getItem(_ => _.RestartMaxTries);
                if (maxTries > 0 && tries >= maxTries)
                {
                    ServiceManager.WriteStartLog(serviceItem, "Restart limit reached (" + tries + "); giving up.");
                    run = false;
                    break;
                }
            }
        }

        private int getItem(Func<ServiceItem, int> selector)
        {
            try { return serviceItem != null ? selector(serviceItem) : 0; }
            catch { return 0; }
        }
    }

    public static class ServiceManager
    {
        public const string Hint = "dkxce console as service v2 (c) github.com/dkxce 2026";
        public const string RegistryValueName = "ServiceAsConsole";

        public static string GetArgValue(string[] args, string key)
        {
            if (args == null || args.Length == 0) return null;
            for (int i = 0; i < args.Length; i++)
            {
                if (args[i].Equals(key, StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                    return args[i + 1];

                string prefix = key + "=";
                if (args[i].StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
                    return args[i].Substring(prefix.Length);
            }
            return null;
        }

        #region Registry

        public static void RegUI(string ServiceName)
        {
            System.Management.ManagementObject service = new System.Management.ManagementObject(String.Format("WIN32_Service.Name='{0}'", ServiceName));
            try
            {
                var paramList = new object[11];
                paramList[5] = true;
                service.InvokeMethod("Change", paramList);
            }
            finally
            {
                service.Dispose();
            }
            try
            {
                string key = @"SYSTEM\CurrentControlSet\Services\" + ServiceName;
                using (RegistryKey rk = Registry.LocalMachine.OpenSubKey(key, true))
                {
                    if (rk == null) return;
                    rk.SetValue("ErrorControl", 1);
                    rk.SetValue("DelayedAutostart", 0);
                    rk.SetValue("FailureActions", new byte[] { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x14, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x60, 0xea, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x60, 0xea, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x60, 0xea, 0x00, 0x00 });
                    ServiceType ServiceType = (ServiceType)(int)(rk.GetValue("type"));
                    ServiceType newType = ServiceType | ServiceType.InteractiveProcess;
                    rk.SetValue("type", (int)newType);
                    rk.SetValue("hint", Hint);
                }
            }
            catch { }
        }

        public static void SetServiceAsConsole(string ServiceName, string yaml)
        {
            try
            {
                string key = @"SYSTEM\CurrentControlSet\Services\" + ServiceName;
                using (RegistryKey rk = Registry.LocalMachine.OpenSubKey(key, true))
                {
                    if (rk == null) return;
                    rk.SetValue(RegistryValueName, yaml ?? string.Empty, RegistryValueKind.String);
                }
            }
            catch { }
        }

        public static string GetServiceAsConsole(string ServiceName)
        {
            try
            {
                string key = @"SYSTEM\CurrentControlSet\Services\" + ServiceName;
                using (RegistryKey rk = Registry.LocalMachine.OpenSubKey(key, false))
                {
                    if (rk == null) return null;
                    return rk.GetValue(RegistryValueName) as string;
                }
            }
            catch
            {
                return null;
            }
        }

        public static Dictionary<string, string> GetServices()
        {
            Dictionary<string, string> result = new Dictionary<string, string>();
            const string servicesPath = @"SYSTEM\CurrentControlSet\Services";
            using (RegistryKey servicesKey = Registry.LocalMachine.OpenSubKey(servicesPath, writable: false))
            {
                if (servicesKey == null) return result;
                foreach (string subKeyName in servicesKey.GetSubKeyNames())
                {
                    try
                    {
                        using (RegistryKey subKey = servicesKey.OpenSubKey(subKeyName, writable: false))
                        {
                            if (subKey?.GetValue("hint") is string hintValue &&
                                string.Equals(hintValue, Hint, StringComparison.OrdinalIgnoreCase))
                            {
                                result.Add(subKeyName, (subKey.GetValue("DisplayName") ?? subKeyName).ToString());
                            }
                        }
                    }
                    catch (System.Security.SecurityException) { }
                }
            }
            return result;
        }

        public static ServiceItem ReadServiceFromRegistry(string systemName)
        {
            string yaml = GetServiceAsConsole(systemName);
            if (string.IsNullOrWhiteSpace(yaml)) return null;

            YamlConfigReader reader = new YamlConfigReader();
            SvcConfig cfg = reader.ParseFromText(yaml);
            if (cfg == null) return null;

            cfg.TryGetBtSystemName(systemName, out ServiceItem item);
            return item;
        }

        #endregion Registry

        #region Service

        private static void RegExeParam(string ServiceName, string exePath)
        {
            try
            {
                string key = @"SYSTEM\CurrentControlSet\Services\" + ServiceName;
                using (RegistryKey rk = Registry.LocalMachine.OpenSubKey(key, true))
                {
                    if (rk == null) return;
                    object current = rk.GetValue("ImagePath");
                    string cur = current as string;
                    if (cur != null && cur.IndexOf("--serviceName=", StringComparison.OrdinalIgnoreCase) < 0 && cur.IndexOf("--serviceName ", StringComparison.OrdinalIgnoreCase) < 0)
                    {
                        string newPath = cur.Trim();
                        if (!newPath.EndsWith("\""))
                            newPath += "\"";
                        newPath += " \"--serviceName=" + ServiceName + "\"";
                        rk.SetValue("ImagePath", newPath, RegistryValueKind.String);
                        Console.WriteLine("  ImagePath updated: " + newPath);
                    }
                    else
                    {
                        Console.WriteLine("  ImagePath already contains --serviceName=");
                    }
                }
            }
            catch (Exception ex)
            {
                Console.WriteLine("  ImagePath update error: " + ex.Message);
            }
        }

        public static void Install(ServiceItem item)
        {
            try
            {
                Console.Write(String.Format("Installing service {0}... ", item.SystemName));
                if (!EventLog.SourceExists(item.SystemName))
                    EventLog.CreateEventSource(item.SystemName, "Application");

                ServiceInstallerLaucher.CurrentItem = item;
                try
                {
                    using (AssemblyInstaller inst = new AssemblyInstaller(typeof(ServiceManager).Assembly, new string[0]))
                    {
                        inst.UseNewContext = true;
                        try
                        {
                            inst.Install(new Hashtable());
                            inst.Commit(new Hashtable());
                            RegUI(item.SystemName);
                            // Save clean YAML fragment of this service only
                            string yaml = YamlConfigReader.SerializeService(item);
                            SetServiceAsConsole(item.SystemName, yaml);
                            RegExeParam(item.SystemName, item.Executable);
                            Console.WriteLine("Installed");
                        }
                        catch (Exception e)
                        {
                            Console.WriteLine("Error: " + e.Message);
                            try { inst.Rollback(new Hashtable()); } catch { }
                            throw;
                        }
                    }
                }
                finally
                {
                    ServiceInstallerLaucher.CurrentItem = null;
                }
            }
            catch (Exception ex)
            {
                Console.WriteLine("Error: " + ex.Message);
            }
        }

        public static void Uninstall(string ServiceName)
        {
            try
            {
                Console.Write(String.Format("Uninstalling service {0}... ", ServiceName));
                ServiceInstallerLaucher.CurrentItem = new ServiceItem
                {
                    ConfigName = ServiceName,
                    SystemName = ServiceName,
                    DisplayName = ServiceName,
                    Description = "",
                    Executable = "",
                    Arguments = "",
                    LogDays = 7
                };
                try
                {
                    using (AssemblyInstaller inst = new AssemblyInstaller(typeof(ServiceManager).Assembly, new string[0]))
                    {
                        inst.UseNewContext = true;
                        try
                        {
                            inst.Uninstall(new Hashtable());
                            Console.WriteLine("Uninstalled");
                        }
                        catch (Exception e)
                        {
                            Console.WriteLine("Error: " + e.Message);
                            throw;
                        }
                    }
                }
                finally
                {
                    ServiceInstallerLaucher.CurrentItem = null;
                }
            }
            catch (Exception ex)
            {
                Console.WriteLine("Error: " + ex.Message);
            }
        }

        public static void Start(string ServiceName)
        {
            try
            {
                ServiceController sc = new ServiceController(ServiceName);
                if (sc.Status == ServiceControllerStatus.Running || sc.Status == ServiceControllerStatus.StartPending)
                {
                    Console.WriteLine("Service is already running");
                }
                else
                {
                    try
                    {
                        Console.Write("Start pending... ");
                        sc.Start();
                        sc.WaitForStatus(ServiceControllerStatus.Running, new TimeSpan(0, 0, 10));
                        if (sc.Status == ServiceControllerStatus.Running)
                            Console.WriteLine("Service started successfully.");
                        else
                            Console.WriteLine("Service not started.  Current State: {0}", sc.Status.ToString("f"));
                    }
                    catch (InvalidOperationException e)
                    {
                        Console.WriteLine($"Error: Could not start the service: {e.Message}");
                    }
                }
            }
            catch (Exception ex)
            {
                Console.WriteLine($"Error: Could not start the service: {ex.Message}");
            }
        }

        public static void Stop(string ServiceName)
        {
            try
            {
                ServiceController sc = new ServiceController(ServiceName);
                if (sc.Status == ServiceControllerStatus.Stopped || sc.Status == ServiceControllerStatus.StopPending)
                {
                    Console.WriteLine("Service is already stopped");
                }
                else
                {
                    try
                    {
                        Console.Write("Stop pending... ");
                        sc.Stop();
                        sc.WaitForStatus(ServiceControllerStatus.Stopped, new TimeSpan(0, 0, 10));
                        if (sc.Status == ServiceControllerStatus.Stopped)
                            Console.WriteLine("Service stopped successfully.");
                        else
                            Console.WriteLine("Service not stopped.  Current State: {0}", sc.Status.ToString("f"));
                    }
                    catch (InvalidOperationException e)
                    {
                        Console.WriteLine($"Error: Could not stop the service: {e.Message}");
                    }
                }
            }
            catch (Exception ex)
            {
                Console.WriteLine($"Error: Could not stop the service: {ex.Message}");
            }
        }

        public static void Restart(string ServiceName)
        {
            Stop(ServiceName);
            Start(ServiceName);
        }

        public static void CheckState(string ServiceName)
        {
            try
            {
                ServiceController sc = new ServiceController(ServiceName);
                Console.WriteLine($"Service state is: {sc.Status}");
            }
            catch (Exception ex)
            {
                Console.WriteLine($"Error: Could not get state of the service: {ex.Message}");
            }
        }

        #endregion Service

        #region Process

        public static void Kill(ServiceItem item)
        {
            if (item == null || string.IsNullOrWhiteSpace(item.Executable)) return;
            string exeName = Path.GetFileNameWithoutExtension(item.Executable);
            try
            {
                Process[] processes = Process.GetProcessesByName(exeName);
                if (processes.Length > 0)
                {
                    Console.WriteLine($"Found {processes.Length} instance(s) of '{exeName}'. Killing...");
                    foreach (Process process in processes)
                    {
                        try
                        {
                            process.Kill();
                            Console.WriteLine($"Process with ID {process.Id} killed successfully.");
                        }
                        catch (Exception ex)
                        {
                            Console.WriteLine($"Error killing process {process.Id}: {ex.Message}");
                        }
                    }
                }
                else
                {
                    Console.WriteLine($"No instances of '{exeName}' found running.");
                }
            }
            catch (Exception ex)
            {
                Console.WriteLine($"An error occurred: {ex.Message}");
            }
        }

        /// <summary>
        /// Graceful stop by StopMethod bitmask:
        ///   1 = WM_CLOSE to process windows, 2 = Ctrl+Break/C, 4 = Terminate, 8 = KillTree (taskkill /T /F).
        /// After each enabled step it waits StopWaitMs for the process(es) to exit.
        /// StopKillTree adds a final tree kill fallback.
        /// </summary>
        public static void StopProcess(ServiceItem item)
        {
            if (item == null || string.IsNullOrWhiteSpace(item.Executable)) return;
            string exeName = Path.GetFileNameWithoutExtension(item.Executable);
            int waitMs = item.StopWaitMs > 0 ? item.StopWaitMs : 0;
            int method = item.StopMethod;

            List<int> pids = GetProcessIdsByName(exeName);
            if (pids.Count == 0)
            {
                WriteStartLog(item, "Stop: no running process found.");
                return;
            }

            WriteStartLog(item, "Stop: found " + pids.Count + " running process(es) [PID: " + string.Join(", ", pids) + "] (StopMethod=" + method + " = " + StopSignals.DescribeMethods(method) + ")...");

            bool TryWaitExit()
            {
                if (waitMs <= 0)
                    return !IsAnyRunning(exeName);
                int waited = 0;
                while (waited < waitMs)
                {
                    if (!IsAnyRunning(exeName)) return true;
                    Thread.Sleep(200);
                    waited += 200;
                }
                return !IsAnyRunning(exeName);
            }

            // 1) WM_CLOSE to the process windows
            if ((method & StopSignals.MethodWindowClose) != 0)
            {
                WriteStartLog(item, "Stop [WM_CLOSE]: sending to windows of PID(s) " + string.Join(", ", GetProcessIdsByName(exeName)) + "...");
                bool anyWindow = false;
                foreach (int pid in GetProcessIdsByName(exeName))
                {
                    try { if (StopSignals.SendWindowClose(pid)) anyWindow = true; }
                    catch (Exception ex) { WriteStartLog(item, "  WM_CLOSE error (PID " + pid + "): " + ex.Message); }
                }
                WriteStartLog(item, "Stop [WM_CLOSE]: status = " + (anyWindow ? "sent to >=1 window" : "no window found to close") + ".");
                if (TryWaitExit()) { WriteStartLog(item, "Stop [WM_CLOSE]: process(es) exited."); return; }
                WriteStartLog(item, "Stop [WM_CLOSE]: process(es) still running after " + waitMs + " ms; next method.");
            }

            // 2) Ctrl+Break / Ctrl+C to the console group
            if ((method & StopSignals.MethodControlBreak) != 0)
            {
                WriteStartLog(item, "Stop [Ctrl+Break]: sending Ctrl+C/Ctrl+Break to PID(s) " + string.Join(", ", GetProcessIdsByName(exeName)) + "...");
                bool anySent = false;
                foreach (int pid in GetProcessIdsByName(exeName))
                {
                    try { if (StopSignals.SendBreakOrControlC(pid)) anySent = true; }
                    catch (Exception ex) { WriteStartLog(item, "  Ctrl+Break error (PID " + pid + "): " + ex.Message); }
                }
                WriteStartLog(item, "Stop [Ctrl+Break]: status = " + (anySent ? "control event generated" : "could not generate control event") + ".");
                if (TryWaitExit()) { WriteStartLog(item, "Stop [Ctrl+Break]: process(es) exited."); return; }
                WriteStartLog(item, "Stop [Ctrl+Break]: process(es) still running after " + waitMs + " ms; next method.");
            }

            // 3) Terminate the process(es)
            if ((method & StopSignals.MethodTerminate) != 0)
            {
                WriteStartLog(item, "Stop [Terminate]: killing PID(s) " + string.Join(", ", GetProcessIdsByName(exeName)) + "...");
                int killed = 0;
                foreach (int pid in GetProcessIdsByName(exeName))
                {
                    try
                    {
                        using (Process p = Process.GetProcessById(pid))
                        {
                            p.Kill();
                            killed++;
                            WriteStartLog(item, "  Terminate: PID " + pid + " terminated.");
                        }
                    }
                    catch (Exception ex) { WriteStartLog(item, "  Terminate error (PID " + pid + "): " + ex.Message); }
                }
                WriteStartLog(item, "Stop [Terminate]: status = " + killed + "/" + pids.Count + " terminated.");
                if (TryWaitExit()) { WriteStartLog(item, "Stop [Terminate]: process(es) exited."); return; }
                WriteStartLog(item, "Stop [Terminate]: process(es) still running after " + waitMs + " ms; next method.");
            }

            // 4) Kill the whole process tree
            if ((method & StopSignals.MethodKillTree) != 0 || item.StopKillTree)
            {
                WriteStartLog(item, "Stop [KillTree]: taskkill /T /F for PID(s) " + string.Join(", ", GetProcessIdsByName(exeName)) + "...");
                int killed = 0;
                foreach (int pid in GetProcessIdsByName(exeName))
                {
                    try
                    {
                        ProcessStartInfo psi = new ProcessStartInfo
                        {
                            FileName = "taskkill.exe",
                            Arguments = "/PID " + pid + " /T /F",
                            UseShellExecute = false,
                            CreateNoWindow = true
                        };
                        using (Process killer = Process.Start(psi))
                        {
                            killer.WaitForExit(5000);
                            WriteStartLog(item, "  KillTree: taskkill /PID " + pid + " /T /F -> exit code " + killer.ExitCode + (killer.ExitCode == 0 ? " (ok)" : " (failed)") + ".");
                        }
                        killed++;
                    }
                    catch (Exception ex) { WriteStartLog(item, "  KillTree error (PID " + pid + "): " + ex.Message); }
                }
                WriteStartLog(item, "Stop [KillTree]: status = " + killed + "/" + pids.Count + " tree kill attempts.");
                if (TryWaitExit()) { WriteStartLog(item, "Stop [KillTree]: process(es) exited."); return; }
            }

            WriteStartLog(item, "Stop: could not fully stop process(es) with StopMethod=" + method + " = " + StopSignals.DescribeMethods(method) + ".");
        }

        private static List<int> GetProcessIdsByName(string exeName)
        {
            List<int> pids = new List<int>();
            try
            {
                foreach (Process p in Process.GetProcessesByName(exeName))
                {
                    try { pids.Add(p.Id); } catch { }
                }
            }
            catch { }
            return pids;
        }

        private static bool IsAnyRunning(string exeName)
        {
            try { return Process.GetProcessesByName(exeName).Length > 0; }
            catch { return false; }
        }

        /// <summary>
        /// Writes a line to the service's log file (non-interactive style prefix).
        /// </summary>
        public static void WriteStartLog(ServiceItem item, string message)
        {
            if (item == null || string.IsNullOrWhiteSpace(item.Executable)) return;
            try
            {
                string file = ResolveFile(item.Executable);
                string onlyExeName = Path.GetFileName(file).ToLower();
                string serviceName = (item.SystemName ?? "service").Trim();
                int logDays = item.LogDays > 0 ? item.LogDays : 7;
                string cd = Path.GetDirectoryName(Assembly.GetEntryAssembly().Location);
                string logDir = Path.Combine(cd, "logs");
                Directory.CreateDirectory(logDir);
                StreamWriter w = LogWriter.GetLogWriter(logDir, onlyExeName, serviceName, logDays);
                w?.WriteLine("[EXE " + DateTime.Now.ToString("HH:mm:ss") + "] " + message);
            }
            catch { }
        }

        private static string ResolveFile(string exeName)
        {
            string cd = Path.GetDirectoryName(Assembly.GetEntryAssembly().Location);
            if (!string.IsNullOrEmpty(exeName) && Path.IsPathRooted(exeName) && File.Exists(exeName))
                return exeName;
            return Path.Combine(cd, Path.GetFileName(exeName));
        }

        private static ExeArchitecture GetArchitecture(ServiceItem item)
        {
            if (item == null || string.IsNullOrWhiteSpace(item.Executable)) return ExeArchitecture.Unknown;
            string file = ResolveFile(item.Executable);
            ExeArchitecture archi = UniversalExeDetector.Detect(file);
            return archi;
        }

        public static void RunConsoled(ServiceItem item, bool suspended = false)
        {            
            if (suspended) RunSuspendedConsoled(item);
            else RunNormalConsoled(item);
        }

        public static void RunNormalConsoled(ServiceItem item)
        {
            if (item == null || string.IsNullOrWhiteSpace(item.Executable)) return;
            string file = ResolveFile(item.Executable);
            ProcessStartInfo StartInfo = new ProcessStartInfo
            {
                FileName = file,
                Arguments = item.Arguments ?? string.Empty,
                UseShellExecute = true,
                WorkingDirectory = Path.GetDirectoryName(file)
            };
            ApplyEnvFile(StartInfo, item);
            try
            {
                using (Process process = new Process())
                {
                    process.StartInfo = StartInfo;
                    process.Start();
                    ApplyProcessCaps(process, item, false, true);
                }
            }
            catch (Exception ex)
            {
                Console.WriteLine($"Launch error: {ex}\r\n", Encoding.UTF8);
            }
        }

        public static void RunSuspendedConsoled(ServiceItem item)
        {
            if (item == null || string.IsNullOrWhiteSpace(item.Executable)) return;
            string file = ResolveFile(item.Executable);

            ProcessStartInfo StartInfo = new ProcessStartInfo
            {
                FileName = file,
                Arguments = item.Arguments ?? string.Empty,
                UseShellExecute = false, // Обязательно false для доступа к StartInfo.EnvironmentVariables
                WorkingDirectory = Path.GetDirectoryName(file)
            };
            ApplyEnvFile(StartInfo, item);

            try
            {
                var (process, threadHandle) = SuspendedProcessLauncher.StartSuspendedConsoled(StartInfo);

                using (process)
                {
                    try
                    {
                        ApplyProcessCaps(process, item, true, true);                        
                    }
                    finally
                    {
                        SuspendedProcessLauncher.ResumeAndCloseThread(threadHandle);
                    }
                }
            }
            catch (Exception ex)
            {
                Console.WriteLine($"Launch error: {ex}\r\n");
            }
        }


        public static int RunConsole(ServiceItem item, bool isUserInteractive = false, bool suspended = false)
        {
            if (suspended) return RunSuspendedConsole(item, isUserInteractive);
            else return RunNormalConsole(item, isUserInteractive);
        }

        public static int RunNormalConsole(ServiceItem item, bool isUserInteractive = false)
        {
            if (item == null || string.IsNullOrWhiteSpace(item.Executable)) return -1;
            string file = ResolveFile(item.Executable);
            string onlyExeName = Path.GetFileName(file).ToLower();
            string args = item.Arguments ?? string.Empty;
            int logDays = item.LogDays > 0 ? item.LogDays : 7;
            int exitCode = 0;

            if (isUserInteractive)
            {
                int width = 80;
                string line = new string('-', width);

                string title = " RUN EXE ";
                int leftPadTitle = (width - title.Length) / 2;
                string centeredTitle = title.PadLeft(leftPadTitle + title.Length, '-').PadRight(width, '-');

                string target = $" {item.SystemName} ";
                string centeredTarget = target.Length >= width ? target
                    : target.PadLeft((width - target.Length) / 2 + target.Length, '-').PadRight(width, '-');

                Console.WriteLine();
                Console.WriteLine(line);
                Console.WriteLine(centeredTitle);
                Console.WriteLine(centeredTarget);
                Console.WriteLine(line);
                Console.WriteLine();
            }

            string cd = Path.GetDirectoryName(Assembly.GetEntryAssembly().Location);
            string logDir = Path.Combine(cd, "logs");
            string serviceName = (item.SystemName ?? "service").Trim();

            if (!item.RedirectStdIO)
            {
                ProcessStartInfo NoRedirectStartInfo = new ProcessStartInfo
                {
                    FileName = file,
                    Arguments = args,
                    UseShellExecute = true,
                    WorkingDirectory = Path.GetDirectoryName(file)
                };
                ApplyEnvFile(NoRedirectStartInfo, item);
                try
                {
                    using (Process process = new Process())
                    {
                        process.StartInfo = NoRedirectStartInfo;
                        process.Start();
                        ApplyProcessCaps(process, item, false, false);
                        if (!isUserInteractive)
                            process.WaitForExit();
                        exitCode = process.HasExited ? process.ExitCode : 0;
                        if (!isUserInteractive && process.HasExited)
                        {
                            Directory.CreateDirectory(logDir);
                            StreamWriter w = LogWriter.GetLogWriter(logDir, onlyExeName, serviceName, logDays);
                            w?.WriteLine("[EXE " + DateTime.Now.ToString("HH:mm:ss") + "] ======== STOPPED with PID " + process.Id + " (exit code " + exitCode + ") ======== " + file);
                        }
                    }
                }
                catch (Exception ex)
                {
                    exitCode = -1;
                    if (isUserInteractive)
                        Console.WriteLine("Launch error: " + ex);
                    else
                    {
                        Directory.CreateDirectory(logDir);
                        StreamWriter w = LogWriter.GetLogWriter(logDir, onlyExeName, serviceName, logDays);
                        w?.WriteLine("[EXE " + DateTime.Now.ToString("HH:mm:ss") + "] Launch error: " + ex);
                    }
                }
                return exitCode;
            }

            if (!isUserInteractive)
            {
                Directory.CreateDirectory(logDir);
                StreamWriter w = LogWriter.GetLogWriter(logDir, onlyExeName, serviceName, logDays);
                w?.WriteLine("[EXE " + DateTime.Now.ToString("HH:mm:ss") + "] ======== STARTED ======== " + file);
            }

            ProcessStartInfo StartInfo = new ProcessStartInfo
            {
                FileName = file,
                Arguments = args,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                UseShellExecute = false,
                CreateNoWindow = true,
                StandardOutputEncoding = Encoding.UTF8,
                WorkingDirectory = Path.GetDirectoryName(file)
            };
            StartInfo.EnvironmentVariables["PYTHONUNBUFFERED"] = "1";
            StartInfo.EnvironmentVariables["PYTHONIOENCODING"] = "utf-8";
            ApplyEnvFile(StartInfo, item);

            try
            {
                using (Process process = new Process())
                {
                    process.StartInfo = StartInfo;
                    object syncLock = new object();

                    process.OutputDataReceived += (sender, e) =>
                    {
                        if (e.Data == null) return;
                        lock (syncLock)
                        {
                            string prefix = "[EXE " + DateTime.Now.ToString("HH:mm:ss") + "] ";
                            Console.WriteLine(prefix + e.Data);
                            if (!isUserInteractive)
                            {
                                StreamWriter w = LogWriter.GetLogWriter(logDir, onlyExeName, serviceName, logDays);
                                w?.WriteLine(prefix + e.Data);
                            }
                        }
                    };

                    process.ErrorDataReceived += (sender, e) =>
                    {
                        if (e.Data == null) return;
                        lock (syncLock)
                        {
                            string prefix = "[EXE " + DateTime.Now.ToString("HH:mm:ss") + "] ";
                            Console.Error.WriteLine(prefix + e.Data);
                            if (!isUserInteractive)
                            {
                                StreamWriter w = LogWriter.GetLogWriter(logDir, onlyExeName, serviceName, logDays);
                                w?.WriteLine(prefix + e.Data);
                            }
                        }
                    };

                    process.Start();
                    ApplyProcessCaps(process, item, false, false);
                    if (!isUserInteractive)
                    {
                        StreamWriter w = LogWriter.GetLogWriter(logDir, onlyExeName, serviceName, logDays);
                        w?.WriteLine("[EXE " + DateTime.Now.ToString("HH:mm:ss") + "] ======== STARTED with PID " + process.Id + " ======== " + file);
                    }
                    process.BeginOutputReadLine();
                    process.BeginErrorReadLine();
                    process.WaitForExit();
                    exitCode = process.ExitCode;
                    if (!isUserInteractive)
                    {
                        StreamWriter w = LogWriter.GetLogWriter(logDir, onlyExeName, serviceName, logDays);
                        w?.WriteLine("[EXE " + DateTime.Now.ToString("HH:mm:ss") + "] ======== STOPPED with PID " + process.Id + " (exit code " + exitCode + ") ======== " + file);
                    }
                }
            }
            catch (Exception ex)
            {
                exitCode = -1;
                if (!isUserInteractive)
                {
                    StreamWriter w = LogWriter.GetLogWriter(logDir, onlyExeName, serviceName, logDays);
                    w?.WriteLine("[EXE " + DateTime.Now.ToString("HH:mm:ss") + "] Launch error: " + ex);
                }
                else
                {
                    Console.WriteLine("Launch error: " + ex);
                }
            }
            return exitCode;
        }

        public static int RunSuspendedConsole(ServiceItem item, bool isUserInteractive = false)
        {
            if (item == null || string.IsNullOrWhiteSpace(item.Executable)) return -1;
            string file = ResolveFile(item.Executable);
            string onlyExeName = Path.GetFileName(file).ToLower();
            string args = item.Arguments ?? string.Empty;
            int logDays = item.LogDays > 0 ? item.LogDays : 7;
            int exitCode = 0;

            if (isUserInteractive)
            {
                int width = 80;
                string line = new string('-', width);

                string title = " RUN EXE ";
                int leftPadTitle = (width - title.Length) / 2;
                string centeredTitle = title.PadLeft(leftPadTitle + title.Length, '-').PadRight(width, '-');

                string target = $" {item.SystemName} ";
                string centeredTarget = target.Length >= width ? target
                    : target.PadLeft((width - target.Length) / 2 + target.Length, '-').PadRight(width, '-');

                Console.WriteLine();
                Console.WriteLine(line);
                Console.WriteLine(centeredTitle);
                Console.WriteLine(centeredTarget);
                Console.WriteLine(line);
                Console.WriteLine();
            }

            string cd = Path.GetDirectoryName(Assembly.GetEntryAssembly().Location);
            string logDir = Path.Combine(cd, "logs");
            string serviceName = (item.SystemName ?? "service").Trim();

            if (!item.RedirectStdIO)
            {
                ProcessStartInfo NoRedirectStartInfo = new ProcessStartInfo
                {
                    FileName = file,
                    Arguments = args,
                    UseShellExecute = false, // false, чтобы сработало ApplyEnvFile; окно создаст CREATE_NEW_CONSOLE
                    WorkingDirectory = Path.GetDirectoryName(file)
                };
                ApplyEnvFile(NoRedirectStartInfo, item);

                try
                {
                    var (process, threadHandle) = SuspendedProcessLauncher.StartSuspendedConsoled(NoRedirectStartInfo);

                    using (process)
                    {
                        try
                        {
                            ApplyProcessCaps(process, item, true, false);
                        }
                        finally
                        {
                            SuspendedProcessLauncher.ResumeAndCloseThread(threadHandle);
                        }

                        if (!isUserInteractive)
                            process.WaitForExit();

                        exitCode = process.HasExited ? process.ExitCode : 0;
                        if (!isUserInteractive && process.HasExited)
                        {
                            Directory.CreateDirectory(logDir);
                            StreamWriter w = LogWriter.GetLogWriter(logDir, onlyExeName, serviceName, logDays);
                            w?.WriteLine("[EXE " + DateTime.Now.ToString("HH:mm:ss") + "] ======== STOPPED with PID " + process.Id + " (exit code " + exitCode + ") ======== " + file);
                        }
                    }
                }
                catch (Exception ex)
                {
                    exitCode = -1;
                    if (isUserInteractive)
                        Console.WriteLine("Launch error: " + ex);
                    else
                    {
                        Directory.CreateDirectory(logDir);
                        StreamWriter w = LogWriter.GetLogWriter(logDir, onlyExeName, serviceName, logDays);
                        w?.WriteLine("[EXE " + DateTime.Now.ToString("HH:mm:ss") + "] Launch error: " + ex);
                    }
                }
                return exitCode;
            }

            if (!isUserInteractive)
            {
                Directory.CreateDirectory(logDir);
                StreamWriter w = LogWriter.GetLogWriter(logDir, onlyExeName, serviceName, logDays);
                w?.WriteLine("[EXE " + DateTime.Now.ToString("HH:mm:ss") + "] ======== STARTED ======== " + file);
            }

            ProcessStartInfo StartInfo = new ProcessStartInfo
            {
                FileName = file,
                Arguments = args,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                UseShellExecute = false,
                CreateNoWindow = true,
                StandardOutputEncoding = Encoding.UTF8,
                WorkingDirectory = Path.GetDirectoryName(file)
            };
            StartInfo.EnvironmentVariables["PYTHONUNBUFFERED"] = "1";
            StartInfo.EnvironmentVariables["PYTHONIOENCODING"] = "utf-8";
            ApplyEnvFile(StartInfo, item);

            try
            {
                var (process, threadHandle, stdOut, stdErr) = SuspendedProcessLauncher.StartSuspended(StartInfo);

                using (process)
                using (stdOut)
                using (stdErr)
                {
                    try
                    {
                        ApplyProcessCaps(process, item, true, false);
                    }
                    finally
                    {
                        SuspendedProcessLauncher.ResumeAndCloseThread(threadHandle);
                    }

                    if (!isUserInteractive)
                    {
                        StreamWriter w = LogWriter.GetLogWriter(logDir, onlyExeName, serviceName, logDays);
                        w?.WriteLine("[EXE " + DateTime.Now.ToString("HH:mm:ss") + "] ======== STARTED with PID " + process.Id + " ======== " + file);
                    }

                    object syncLock = new object();

                    Task outTask = Task.Run(async () =>
                    {
                        string line;
                        while ((line = await stdOut.ReadLineAsync()) != null)
                        {
                            lock (syncLock)
                            {
                                string prefix = "[EXE " + DateTime.Now.ToString("HH:mm:ss") + "] ";
                                Console.WriteLine(prefix + line);
                                if (!isUserInteractive)
                                {
                                    StreamWriter w = LogWriter.GetLogWriter(logDir, onlyExeName, serviceName, logDays);
                                    w?.WriteLine(prefix + line);
                                }
                            }
                        }
                    });

                    Task errTask = Task.Run(async () =>
                    {
                        string line;
                        while ((line = await stdErr.ReadLineAsync()) != null)
                        {
                            lock (syncLock)
                            {
                                string prefix = "[EXE " + DateTime.Now.ToString("HH:mm:ss") + "] ";
                                Console.Error.WriteLine(prefix + line);
                                if (!isUserInteractive)
                                {
                                    StreamWriter w = LogWriter.GetLogWriter(logDir, onlyExeName, serviceName, logDays);
                                    w?.WriteLine(prefix + line);
                                }
                            }
                        }
                    });

                    process.WaitForExit();
                    Task.WaitAll(outTask, errTask);

                    exitCode = process.ExitCode;
                    if (!isUserInteractive)
                    {
                        StreamWriter w = LogWriter.GetLogWriter(logDir, onlyExeName, serviceName, logDays);
                        w?.WriteLine("[EXE " + DateTime.Now.ToString("HH:mm:ss") + "] ======== STOPPED with PID " + process.Id + " (exit code " + exitCode + ") ======== " + file);
                    }
                }
            }
            catch (Exception ex)
            {
                exitCode = -1;
                if (!isUserInteractive)
                {
                    StreamWriter w = LogWriter.GetLogWriter(logDir, onlyExeName, serviceName, logDays);
                    w?.WriteLine("[EXE " + DateTime.Now.ToString("HH:mm:ss") + "] Launch error: " + ex);
                }
                else
                {
                    Console.WriteLine("Launch error: " + ex);
                }
            }
            return exitCode;
        }


        /// <summary>
        /// Writes a [NETHOOK] status line: to the service log when RedirectStdIO
        /// is enabled, otherwise to stderr.
        /// </summary>
        private static void NetHookLog(ServiceItem item, string message, bool consoled)
        {
            string line = "[NETHOOK " + DateTime.Now.ToString("HH:mm:ss") + "] " + message;
            if ((!consoled) && item != null && item.RedirectStdIO)
            {
                try
                {
                    string cd = Path.GetDirectoryName(Assembly.GetEntryAssembly().Location) ?? ".";
                    string logDir = Path.Combine(cd, "logs");
                    string exe = Path.GetFileName(ResolveFile(item.Executable)).ToLower();
                    string serviceName = (item.SystemName ?? "service").Trim();
                    int logDays = item.LogDays > 0 ? item.LogDays : 7;
                    StreamWriter w = LogWriter.GetLogWriter(logDir, exe, serviceName, logDays);
                    if (w != null)
                    {
                        w.WriteLine(line);
                        return;
                    };
                } catch { };
            }
            Console.WriteLine(line);
        }

        /// <summary>
        /// Log path passed to NetHook: logs\&lt;exeName&gt;-&lt;svcName&gt;-[DATE]-log.txt.
        /// The DLL replaces [DATE] with the current yyyyMMdd and rolls the file daily.
        /// </summary>
        public static string NetHookLogPath(ServiceItem item)
        {
            string hostDir = Path.GetDirectoryName(Assembly.GetEntryAssembly().Location) ?? ".";
            string exeName = Path.GetFileName(item != null ? item.Executable : null);
            if (string.IsNullOrWhiteSpace(exeName)) exeName = "app.exe";
            string svcName = (item != null && item.SystemName != null ? item.SystemName : "service").Trim();
            string fileName = exeName.ToLowerInvariant() + "-" + svcName + "-NetHook-[DATE]-log.txt";
            return Path.Combine(hostDir, "logs", fileName);
        }

        public static string GetTempFileName(string ext, string ver)
        {
            return Path.Combine(Path.GetTempPath(), $"ConsoleAsService-5144d47f09b7-v{ver}.{ext}");
        }

        private static void InjectProcess(Process process, ServiceItem item, bool is64bit = true, bool consoled = false)
        {
            if (process == null || item == null || item.NetHook == null || !item.NetHook.Enabled) return;            

            Func<bool, string> Bool01 = v => v ? "1" : "0";
            try
            {
                // C:\Windows\SystemTemp -OR- C:\Users\%USER%\AppData\Local\Temp
                string exePath = GetTempFileName("exe", (is64bit ? "64" : "32"));
                if (!File.Exists(exePath))
                    MyApp.Resources.FileStorage.SaveFile(
                        is64bit ? MyApp.Resources.FileStorage.File_NetHook64Inject_exe : MyApp.Resources.FileStorage.File_NetHook32Inject_exe
                        , exePath);

                string dllPath = GetTempFileName("dll", (is64bit ? "64" : "32"));                                
                if (!File.Exists(dllPath))
                    MyApp.Resources.FileStorage.SaveFile(
                        is64bit ? MyApp.Resources.FileStorage.File_NetHook64_dll : MyApp.Resources.FileStorage.File_NetHook32_dll
                        , dllPath);

                NetHookOptions nh = item.NetHook;
                string type = string.IsNullOrWhiteSpace(nh.ProxyType) ? "socks5" : nh.ProxyType.Trim().ToLowerInvariant();
                bool tls = nh.ProxyTls || type == "https";

                StringBuilder args = new StringBuilder();
                args.Append('"').Append(process.Id).Append("\" \"").Append(dllPath).Append('"');
                args.Append(" enabled=").Append(Bool01(nh.Enabled));
                args.Append(" logdebug=").Append(Bool01(nh.LogDebug));
                args.Append(" logfallback=").Append(Bool01(nh.LogFallback));
                args.Append(" fallbackdirect=").Append(Bool01(nh.FallbackDirect));
                args.Append(" noproxy=\"").Append(nh.NoProxy ?? "").Append('"');
                args.Append(" rdns=").Append(Bool01(nh.RemoteDns));
                args.Append(" udp=").Append(Bool01(nh.Udp));
                args.Append(" type=").Append(type);
                args.Append(" tls=").Append(Bool01(tls));
                args.Append(" insecure=").Append(Bool01(nh.ProxyTlsInsecure));
                args.Append(" bypass=").Append(Bool01(nh.BypassLocal));
                args.Append(" host=\"").Append(nh.ProxyHost ?? "127.0.0.1").Append('"');
                args.Append(" port=").Append(nh.ProxyPort > 0 ? nh.ProxyPort : 1080);
                args.Append(" user=\"").Append(nh.ProxyUser ?? "").Append('"');
                args.Append(" pass=\"").Append(nh.ProxyPass ?? "").Append('"');
                args.Append(" log=\"").Append(nh.Log ? NetHookLogPath(item) : "").Append('"');

                ProcessStartInfo psi = new ProcessStartInfo(exePath, args.ToString());
                psi.UseShellExecute = false;
                psi.CreateNoWindow = true;
                psi.RedirectStandardOutput = true;
                psi.RedirectStandardError = true;

                using (Process inj = Process.Start(psi))
                {
                    if (inj != null)
                    {
                        string outText = inj.StandardOutput.ReadToEnd();
                        string errText = inj.StandardError.ReadToEnd();
                        inj.WaitForExit(20000);
                        if (inj.ExitCode == 0)
                            NetHookLog(item, "injected into pid " + process.Id + " (" + outText.Replace("\r", " ").Replace("\n", " ").Trim() + ")", consoled);
                        else
                            NetHookLog(item, "inject failed: " + errText.Trim(), consoled);
                    }
                }
            }
            catch (Exception ex)
            {
                NetHookLog(item, ex.Message, consoled);
            }
        }

        public static void ApplyProcessCaps(Process process, ServiceItem item, bool suspended = false, bool consoled = false)
        {
            if (process == null || item == null || process.HasExited) return;
            try {
                if (!string.IsNullOrWhiteSpace(item.PriorityClass))
                {
                    ProcessPriorityClass cls;
                    switch (item.PriorityClass.Trim().ToLowerInvariant())
                    {
                        case "idle": cls = ProcessPriorityClass.Idle; break;
                        case "belownormal": cls = ProcessPriorityClass.BelowNormal; break;
                        case "abovenormal": cls = ProcessPriorityClass.AboveNormal; break;
                        case "high": cls = ProcessPriorityClass.High; break;
                        case "realtime": cls = ProcessPriorityClass.RealTime; break;
                        default: cls = ProcessPriorityClass.Normal; break;
                    }
                    process.PriorityClass = cls;
                }
                if (item.ProcessorAffinity != 0)
                {
                    process.ProcessorAffinity = (IntPtr)(long)item.ProcessorAffinity;
                }
                if (item.Mute)
                {
                    // Заглушить аудио процесса: ждём, пока приложение создаст
                    // аудио-сессию (обычно в течение первых секунд), и мутируем.
                    uint pid = (uint)process.Id;
                    System.Threading.Tasks.Task.Run(() =>
                    {
                        for (int attempt = 0; attempt < 10; attempt++)
                        {
                            try
                            {
                                bool? muted = AudioMuter.GetApplicationMute(pid);
                                if (muted.HasValue)
                                {
                                    AudioMuter.SetApplicationMute(pid, true);
                                    return;
                                };
                            }
                            catch { }
                            System.Threading.Thread.Sleep(500);
                        };
                    });
                }
            } catch { /* не критично: если не удалось — оставляем как есть */ }

            if (suspended)
            {
                try {
                    ExeArchitecture exea = GetArchitecture(item);
                    if (exea == ExeArchitecture.X64 || exea == ExeArchitecture.AnyCpu || exea == ExeArchitecture.Arm64)
                        InjectProcess(process, item, true, consoled);
                    if (exea == ExeArchitecture.X86 || exea == ExeArchitecture.AnyCpuPrefer32 || exea == ExeArchitecture.Arm32)
                        InjectProcess(process, item, false, consoled);
                } catch { /* не критично: если не удалось — оставляем как есть */ }
            };
        }

        /// <summary>
        /// Loads KEY=VALUE lines (and 'export KEY=VALUE') from the EnvFile into the
        /// process environment. Path is resolved relative to the executable directory,
        /// then to the service host directory.
        /// </summary>
        public static void ApplyEnvFile(ProcessStartInfo psi, ServiceItem item)
        {
            if (psi == null || item == null || string.IsNullOrWhiteSpace(item.EnvFile)) return;
            string envPath = item.EnvFile;
            try
            {
                if (!Path.IsPathRooted(envPath))
                {
                    string baseDir = Path.GetDirectoryName(ResolveFile(item.Executable));
                    string try1 = Path.Combine(baseDir ?? ".", envPath);
                    if (File.Exists(try1)) envPath = try1;
                    else
                    {
                        string try2 = Path.Combine(Path.GetDirectoryName(Assembly.GetEntryAssembly().Location) ?? ".", envPath);
                        if (File.Exists(try2)) envPath = try2;
                    }
                }

                if (!File.Exists(envPath)) return;
                foreach (string rawLine in File.ReadAllLines(envPath, Encoding.UTF8))
                {
                    string line = rawLine.Trim();
                    if (line.Length == 0 || line.StartsWith("#") || line.StartsWith(";")) continue;
                    if (line.StartsWith("export ", StringComparison.OrdinalIgnoreCase))
                        line = line.Substring("export ".Length).TrimStart();

                    int eq = line.IndexOf('=');
                    if (eq <= 0) continue;
                    string key = line.Substring(0, eq).Trim();
                    string value = line.Substring(eq + 1).Trim();
                    if (key.Length == 0) continue;

                    if (value.Length >= 2 &&
                        ((value.StartsWith("\"") && value.EndsWith("\"")) ||
                         (value.StartsWith("'") && value.EndsWith("'"))))
                        value = value.Substring(1, value.Length - 2);

                    psi.EnvironmentVariables[key] = value;
                }
            }
            catch { }
        }

        #endregion Process
    }

    public static class LogWriter
    {
        private static string _currentLogDay = "";
        private static StreamWriter _logWriter = null;
        private static int _logDays = 7;
        private static readonly object _logLock = new object();

        public static string LogFileName(string exe, string serviceName) =>
            $"{exe}-{serviceName}-" + DateTime.Now.ToString("yyyyMMdd") + "-log.txt";

        public static StreamWriter GetLogWriter(string logDir, string exe, string serviceName, int logDays = 7)
        {
            lock (_logLock)
            {
                string day = DateTime.Now.ToString("yyyyMMdd");
                if (_logWriter == null || day != _currentLogDay)
                {
                    if (_logWriter != null)
                    {
                        try { _logWriter.Flush(); _logWriter.Dispose(); }
                        catch (Exception ex) { Console.WriteLine("  Log close error: " + ex.Message); }
                        _logWriter = null;
                    }
                    _currentLogDay = day;
                    _logDays = logDays > 0 ? logDays : 7;
                    string logPath = Path.Combine(logDir, LogFileName(exe, serviceName));
                    try
                    {
                        Directory.CreateDirectory(logDir);
                        _logWriter = new StreamWriter(logPath, true, Encoding.UTF8) { AutoFlush = true };
                        PruneOldLogs(logDir, _logDays);
                    }
                    catch (Exception ex)
                    {
                        Console.WriteLine("  Log open error: " + ex.Message);
                        _logWriter = null;
                    }
                }
                return _logWriter;
            }
        }

        public static void CloseLog()
        {
            lock (_logLock)
            {
                if (_logWriter != null)
                {
                    try { _logWriter.Flush(); _logWriter.Dispose(); }
                    catch (Exception ex) { Console.WriteLine("  Log close error: " + ex.Message); }
                    _logWriter = null;
                }
            }
        }

        public static void PruneOldLogs(string logDir, int days = 7)
        {
            if (string.IsNullOrEmpty(logDir) || !Directory.Exists(logDir)) return;
            if (days <= 0) days = 7;
            try
            {
                DateTime cutoff = DateTime.Now.AddDays(-days);
                foreach (string file in Directory.GetFiles(logDir, "*-log.txt"))
                {
                    try
                    {
                        if (File.GetLastWriteTime(file) < cutoff) File.Delete(file);
                    }
                    catch (Exception ex)
                    {
                        Console.WriteLine("  Log prune error: " + ex.Message);
                    }
                }
            }
            catch (Exception ex)
            {
                Console.WriteLine("  Log prune error: " + ex.Message);
            }
        }
    }

    [RunInstaller(true)]
    public sealed class ServiceProcessInstallerLaucher : ServiceProcessInstaller
    {
        public ServiceProcessInstallerLaucher()
        {
            this.Account = ServiceAccount.LocalSystem;
            this.Username = null;
            this.Password = null;
        }
    }

    [RunInstaller(true)]
    public sealed class ServiceInstallerLaucher : System.ServiceProcess.ServiceInstaller
    {
        /// <summary>
        /// Current service item for install/uninstall. Set before AssemblyInstaller runs;
        /// the installer picks ServiceName/DisplayName/Description from here.
        /// </summary>
        public static ServiceItem CurrentItem = null;

        public ServiceInstallerLaucher()
        {
            ApplyCurrent();
        }

        private void ApplyCurrent()
        {
            ServiceItem it = CurrentItem;
            if (it != null)
            {
                this.Description = it.Description;
                this.DisplayName = it.DisplayName;
                this.ServiceName = it.SystemName;
            }
            this.StartType = ServiceStartMode.Automatic;
        }

        public override void Install(System.Collections.IDictionary stateSaver)
        {
            ApplyCurrent();
            base.Install(stateSaver);
        }

        public override void Uninstall(System.Collections.IDictionary savedState)
        {
            ApplyCurrent();
            base.Uninstall(savedState);
        }
    }

    internal static class Program
    {
        /// <summary>
        /// Set when a service was removed from the service menu: unwind to the main menu
        /// instead of returning to the previous submenu.
        /// </summary>
        private static bool ReturnToMainMenu = false;

        [STAThread]
        static void Main(string[] args)
        {
            // Running as Windows service: --serviceName=<SystemName>
            string serviceName = ServiceManager.GetArgValue(args, "--serviceName");
            if (!string.IsNullOrEmpty(serviceName) && !Environment.UserInteractive)
            {
                ServiceItem item = ServiceManager.ReadServiceFromRegistry(serviceName);
                if (item == null) return;
                ServiceBase[] ServicesToRun;
                ServicesToRun = new ServiceBase[] { new ServiceLauncher(item) };
                ServiceBase.Run(ServicesToRun);
                return;
            };

            // Console (UserInteractive) mode
            ConsoleHelper.InitializeConsole();
            Console.WriteLine();
            Console.Clear();

            string workingDir = Path.GetDirectoryName(Assembly.GetExecutingAssembly().Location);
            try { Directory.SetCurrentDirectory(workingDir); } catch { }

            // find valid .yml files with the ConsoleAsService: v1 header in current folder
            ScanConfigFiles();

            while (true)
            {
                ShowMainMenu(out string choice);
                if (choice == null) break; // Esc
                if (choice == "EXIT") break;
            }
        }

        private static void ScanConfigFiles()
        {
            string dir = Directory.GetCurrentDirectory();
            Console.WriteLine($"Scanning {dir} for *.yml ...");
            YamlConfigReader reader = new YamlConfigReader();
            foreach (string file in Directory.GetFiles(dir, "*.yml"))
            {
                SvcConfig cfg = reader.ReadFromFile(file);
                if (cfg != null)
                    Console.WriteLine($"  found: {Path.GetFileName(file)} (services: {cfg.Services.Count})");
            }
        }

        private static string DialogPickFile()
        {
            string current = Directory.GetCurrentDirectory();

            while (true)
            {
                List<string> options = new List<string>();

                // Parent
                DirectoryInfo parent = Directory.GetParent(current);
                options.Add(parent != null ? $"[..] {parent.FullName}" : "[..]");

                // Drives (only at root level, i.e. when current is a drive root like C:\)
                bool isRoot = current.Length == 3 && current[1] == ':' && current[2] == '\\';
                if (isRoot)
                {
                    foreach (string drive in Directory.GetLogicalDrives())
                        options.Add($"[drive] {drive}");
                }

                // Subdirectories
                List<string> dirs = new List<string>();
                try { dirs = Directory.GetDirectories(current).OrderBy(d => d, StringComparer.OrdinalIgnoreCase).ToList(); }
                catch { }

                foreach (string dir in dirs)
                    options.Add($"[dir] {Path.GetFileName(dir)}");

                // .yml files
                List<string> files = new List<string>();
                try { files = Directory.GetFiles(current, "*.yml").OrderBy(f => f, StringComparer.OrdinalIgnoreCase).ToList(); }
                catch { }

                foreach (string file in files)
                    options.Add($"[yml] {Path.GetFileName(file)}");

                options.Add("-");
                options.Add("Cancel");

                ConsoleMenu picker = new ConsoleMenu($"Select .yml file - {current}", options);
                picker.ItemColor = s => s.StartsWith("[yml]") ? ConsoleColor.Red : (ConsoleColor?)null;
                int res = picker.Show(0, Console.CursorTop);
                Console.Clear();
                if (res < 0) return null;

                string selected = options[res];
                if (selected == "Cancel") return null;

                if (selected.StartsWith("[..]"))
                {
                    if (parent != null) current = parent.FullName;
                    continue;
                }

                if (selected.StartsWith("[drive]"))
                {
                    string drive = selected.Substring("[drive] ".Length).Trim();
                    current = drive;
                    continue;
                }

                if (selected.StartsWith("[dir]"))
                {
                    string name = selected.Substring("[dir] ".Length);
                    current = Path.Combine(current, name);
                    continue;
                }

                if (selected.StartsWith("[yml]"))
                {
                    string name = selected.Substring("[yml] ".Length);
                    return Path.Combine(current, name);
                }
            }
        }

        private static void ShowMainMenu(out string choice)
        {
            choice = null;

            while (true)
            {
                // Rebuild menu
                List<string> items = new List<string>();
                items.Add("File settings");

                YamlConfigReader reader = new YamlConfigReader();
                List<string> files = new List<string>();
                try { files = Directory.GetFiles(Directory.GetCurrentDirectory(), "*.yml").OrderBy(f => f, StringComparer.OrdinalIgnoreCase).ToList(); }
                catch { };
                if(files.Count == 0) { try { YamlConfigReader.CreateDefaultConfig(); files.Add("default_config.yml"); } catch { }; };

                YamlConfigReader r = new YamlConfigReader();
                List<KeyValuePair<string, ServiceItem>> fileServices = new List<KeyValuePair<string, ServiceItem>>();
                foreach (string file in files)
                {
                    SvcConfig cfg = r.ReadFromFile(file);
                    if (cfg == null) continue;
                    foreach (KeyValuePair<string, ServiceItem> kvp in cfg.Services)
                        fileServices.Add(new KeyValuePair<string, ServiceItem>(kvp.Key, kvp.Value));
                }

                Dictionary<string, string> installed = ServiceManager.GetServices();

                List<string> options = new List<string>();
                options.Add("File settings");
                options.Add("Installed services");
                options.Add("-");
                options.Add("Exit");

                ConsoleMenu menu = new ConsoleMenu("ConsoleAsService", options);
                Console.WriteLine(menu.GetLineWidthed(" dkxce console as service v2 ", '─', '┌', '┐'));
                Console.WriteLine(menu.GetLineWidthed($"  files: {files.Count}  services: {installed.Count}  ", ' ', '│', '│', -1));
                Console.WriteLine(menu.GetLineWidthed("", '─', '└', '┘'));
                int res = menu.Show(0, Console.CursorTop);
                Console.Clear();

                if (res < 0) { choice = null; return; }

                if (options[res] == "Exit") { choice = "EXIT"; return; }
                if (res == 0) { ShowFileSettingsMenu(); ReturnToMainMenu = false; continue; }
                if (res == 1) { ShowInstalledServicesMenu(); ReturnToMainMenu = false; continue; }
            }
        }
    private static void ShowFileSettingsMenu()
        {
            while (true)
            {
                YamlConfigReader r = new YamlConfigReader();
                List<string> files = new List<string>();
                try { files = Directory.GetFiles(Directory.GetCurrentDirectory(), "*.yml").OrderBy(f => f, StringComparer.OrdinalIgnoreCase).ToList(); }
                catch { }

                List<string> options = new List<string>();
                foreach (string file in files)
                {
                    SvcConfig cfg = r.ReadFromFile(file);
                    if (cfg == null)
                        options.Add($"{Path.GetFileName(file)} (invalid)");
                    else
                        options.Add($"{Path.GetFileName(file)} ({cfg.Services.Count})");
                }
                options.Add("-");
                options.Add("Load settings from file");
                options.Add("-");
                options.Add("Back");
                options.Add("Exit");

                ConsoleMenu menu = new ConsoleMenu("File settings", options);
                int res = menu.Show(0, Console.CursorTop);
                Console.Clear();
                if (res < 0) return;

                if (options[res] == "Exit") Environment.Exit(0);
                if (options[res] == "Back") return;

                int loadIndex = files.Count + 1; // files[0..files.Count-1], '-', "Load settings from file"
                if (res == loadIndex)
                {
                    string picked = DialogPickFile();
                    if (picked != null)
                    {
                        SvcConfig cfg = r.ReadFromFile(picked);
                        if (cfg != null)
                        {
                            Console.WriteLine($"Loaded file: {picked} (services: {cfg.Services.Count})");
                            if (cfg.Services.Count == 1)
                            {
                                // Единственный сервис — сразу его меню.
                                var only = new List<KeyValuePair<string, ServiceItem>>(cfg.Services)[0];
                                ServiceMenu(only.Value);
                                if (ReturnToMainMenu) return;
                            }
                            else
                            {
                                ShowConfigServicesMenu(picked, cfg);
                            }
                        }
                        else
                        {
                            Console.WriteLine($"File {picked} is not a valid ConsoleAsService v1 config");
                        }
                    }
                }
                else if (res >= 0 && res < files.Count)
                {
                    string f = files[res];
                    SvcConfig cfg = r.ReadFromFile(f);
                    if (cfg != null)
                    {
                        if (cfg.Services.Count == 1)
                        {
                            // Единственный сервис — сразу его меню.
                            var only = new List<KeyValuePair<string, ServiceItem>>(cfg.Services)[0];
                            ServiceMenu(only.Value);
                            if (ReturnToMainMenu) return;
                        }
                        else
                        {
                            ShowConfigServicesMenu(f, cfg);
                        }
                    }
                    else
                        Console.WriteLine($"File {f} is not a valid ConsoleAsService v1 config");
                }
            }
        }

        private static void ShowConfigServicesMenu(string filePath, SvcConfig cfg)
        {
            while (true)
            {
                List<string> options = new List<string>();
                foreach (KeyValuePair<string, ServiceItem> kvp in cfg.Services)
                    options.Add($"{kvp.Key} - {kvp.Value.DisplayName}");
                options.Add("-");
                options.Add("Back");
                options.Add("Exit");

                ConsoleMenu menu = new ConsoleMenu($"Services: {Path.GetFileName(filePath)}", options);
                int res = menu.Show(0, Console.CursorTop);
                Console.Clear();
                if (res < 0) return;
                if (options[res] == "Exit") Environment.Exit(0);
                if (options[res] == "Back") return;

                var kvps = new List<KeyValuePair<string, ServiceItem>>(cfg.Services);
                if (res >= 0 && res < kvps.Count)
                {
                    ServiceMenu(kvps[res].Value);
                    if (ReturnToMainMenu) return;
                }
            }
        }

        private static void ShowInstalledServicesMenu()
        {
            while (true)
            {
                Dictionary<string, string> installed = ServiceManager.GetServices();
                List<string> options = new List<string>();
                if (installed.Count == 0)
                {
                    options.Add("No installed services");
                    options.Add("-");
                    options.Add("Back");
                    options.Add("Exit");
                }
                else
                {
                    foreach (KeyValuePair<string, string> kvp in installed)
                        options.Add($"{kvp.Value} ({kvp.Key})");
                    options.Add("-");
                    options.Add("Back");
                    options.Add("Exit");
                }

                ConsoleMenu menu = new ConsoleMenu("Installed services", options);
                int res = menu.Show(0, Console.CursorTop);
                Console.Clear();
                if (res < 0) return;
                if (options[res] == "Exit") Environment.Exit(0);

                if (installed.Count == 0)
                {
                    if (res == 0 || options[res] == "Back") return;
                }
                else
                {
                    if (options[res] == "Back") return;
                    string systemName = installed.Keys.ElementAt(res);
                    ServiceItem item = ServiceManager.ReadServiceFromRegistry(systemName);
                    if (item == null)
                    {
                        // No config in registry - build a stub for the menu
                        item = new ServiceItem
                        {
                            ConfigName = systemName,
                            SystemName = systemName,
                            DisplayName = systemName,
                            Description = "",
                            Executable = "",
                            Arguments = "",
                            LogDays = 7
                        };
                    }
                    ServiceMenu(item);
                    if (ReturnToMainMenu) return;
                }
            }
        }

        private static void NetHookMenu(ServiceItem item)
        {
            while (true)
            {
                List<string> options = new List<string>();
                options.Add("Show Main Configuration");
                options.Add("-");
                options.Add("Back");
                options.Add("Exit");

                ConsoleMenu menu = new ConsoleMenu(item.SystemName + " / NetHook", options);
                NetHookOptions nh = item.NetHook ?? new NetHookOptions();
                menu.WriteBoxLine($"  Log            : {(nh.Log ? "on" : "off")}");
                menu.WriteBoxLine($"  LogPath        : {(nh.Log ? ServiceManager.NetHookLogPath(item) : "(disabled)")}");

                Console.WriteLine(menu.GetLineWidthed(" NetHook configuration ", '─', '┌', '┐'));
                menu.WriteBoxLine($"  Enabled        : {(nh.Enabled ? "true" : "false")}");
                menu.WriteBoxLine($"  LogDebug       : {(nh.LogDebug ? "true" : "false")}");
                menu.WriteBoxLine($"  LogFallback    : {(nh.LogFallback ? "true" : "false")}");
                menu.WriteBoxLine($"  FallbackDirect : {(nh.FallbackDirect ? "allow direct" : "block")}");
                menu.WriteBoxLine($"  NoProxy        : {(string.IsNullOrWhiteSpace(nh.NoProxy) ? "(none)" : nh.NoProxy)}");
                menu.WriteBoxLine($"  RemoteDns      : {(nh.RemoteDns ? "true" : "false")}");
                menu.WriteBoxLine($"  Udp            : {(nh.Udp ? "true" : "false")}");
                menu.WriteBoxLine($"  ProxyType      : {nh.ProxyType}");
                menu.WriteBoxLine($"  Proxy          : {nh.ProxyHost}:{nh.ProxyPort}");
                menu.WriteBoxLine($"  ProxyTls       : {(nh.ProxyTls ? "true" : "false")}, insecure = {(nh.ProxyTlsInsecure ? "true" : "false")}");
                menu.WriteBoxLine($"  ProxyUser      : {(string.IsNullOrEmpty(nh.ProxyUser) ? "(none)" : nh.ProxyUser)}");
                menu.WriteBoxLine($"  ProxyPass      : {(string.IsNullOrEmpty(nh.ProxyPass) ? "(none)" : "***")}");
                menu.WriteBoxLine($"  Dll            : {(string.IsNullOrWhiteSpace(nh.Dll) ? "(auto by bitness)" : nh.Dll)}");
                Console.WriteLine(menu.GetLineWidthed("", '─', '└', '┘'));

                int res = menu.Show(0, Console.CursorTop);
                Console.Clear();
                if (res < 0) return;
                if (options[res] == "Exit") Environment.Exit(0);
                if (options[res] == "Back") return;
                if (options[res] == "Show Main Configuration") return;
            }
        }

        private static void ServiceMenu(ServiceItem item)
        {
            while (true)
            {
                List<string> options = new List<string>();                
                options.Add("Start Service");
                options.Add("Stop Service");
                options.Add("Restart Service");
                options.Add("Service State");
                options.Add("Run Console (Current View)");
                options.Add("Run Console (New View)");
                options.Add("Kill Running Process");
                options.Add("-");
                options.Add("Show NetHook Configuration");
                options.Add("-");
                options.Add("Install Service");
                options.Add("Remove Service");
                options.Add("-");
                options.Add("Back");
                options.Add("Exit");

                ConsoleMenu menu = new ConsoleMenu(item.SystemName, options);
                // Header: all parameters
                Console.WriteLine(menu.GetLineWidthed(" dkxce console as service v2 ", '─', '┌', '┐'));
                menu.WriteBoxLine($"  ConfigName : {item.ConfigName}");
                menu.WriteBoxLine($"  SystemName : {item.SystemName}");
                menu.WriteBoxLine($"  DisplayName: {item.DisplayName}");
                menu.WriteBoxLine($"  Description: {item.Description}");
                menu.WriteBoxLine($"  Executable : {item.Executable}");
                menu.WriteBoxLine($"  Arguments  : {item.Arguments}");
                menu.WriteBoxLine($"  Logging    : RedirectStdIO = {(item.RedirectStdIO ? "true" : "false")}, LogDays = {item.LogDays}");
                menu.WriteBoxLine($"  Stop      : StopWaitMs = {item.StopWaitMs}, StopKillTree = {(item.StopKillTree ? "true" : "false")}, StopMethod = {item.StopMethod} ({StopSignals.DescribeMethods(item.StopMethod)})");
                menu.WriteBoxLine($"  Restart   : DelayMs = {item.RestartDelayMs}, MaxTries = {(item.RestartMaxTries == int.MaxValue ? "unlimited" : item.RestartMaxTries.ToString())}");
                menu.WriteBoxLine($"  Processing: PriorityClass = {(string.IsNullOrEmpty(item.PriorityClass) ? "Normal" : item.PriorityClass)}, ProcessorAffinity = {(item.ProcessorAffinity == 0 ? "all" : "0x" + item.ProcessorAffinity.ToString("X"))}, Mute = {(item.Mute ? "true" : "false")}");
                menu.WriteBoxLine($"  EnvFile   : {item.EnvFile}");
                menu.WriteBoxLine($"  NetHook   : {(item.NetHook != null && item.NetHook.Enabled ? "enabled" : "disabled")}, {item.NetHook?.ProxyType ?? "socks5"} {item.NetHook?.ProxyHost ?? "127.0.0.1"}:{item.NetHook?.ProxyPort ?? 1080}");
                Console.WriteLine(menu.GetLineWidthed("", '─', '└', '┘'));

                int res = menu.Show(0, Console.CursorTop);
                Console.Clear();
                if (res < 0) return;
                if (options[res] == "Exit") Environment.Exit(0);
                if (options[res] == "Back") return;

                if (options[res] == "Install Service") ServiceManager.Install(item);
                if (options[res] == "Start Service") ServiceManager.Start(item.SystemName);
                if (options[res] == "Stop Service") ServiceManager.Stop(item.SystemName);
                if (options[res] == "Restart Service") ServiceManager.Restart(item.SystemName);
                if (options[res] == "Service State") ServiceManager.CheckState(item.SystemName);
                if (options[res] == "Run Console (Current View)") ServiceManager.RunConsole(item, true, item?.NetHook?.Enabled ?? false);
                if (options[res] == "Run Console (New View)") ServiceManager.RunConsoled(item, item?.NetHook?.Enabled ?? false);
                if (options[res] == "Kill Running Process") ServiceManager.Kill(item);
                if (options[res] == "Show NetHook Configuration") NetHookMenu(item);
                if (options[res] == "Remove Service")
                {
                    ServiceManager.Uninstall(item.SystemName);
                    ReturnToMainMenu = true;
                    return;
                }
            }
        }
    }
}











