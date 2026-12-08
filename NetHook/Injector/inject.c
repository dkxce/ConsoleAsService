// NetHookInject.exe <pid|name> [dll_path] [key=value ...]
// Injects the NetHook DLL and passes the configuration through the NH_SetConfig export
// (no ini file). Requires administrator rights for processes of other users.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "..\NetHook\NetHookConfig.h"

#define DONT_RESOLVE_DLL_REFERENCES 0x00000001

static DWORD FindPidByName(const char* name)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32 pe;
    pe.dwSize = sizeof(pe);
    DWORD pid = 0;
    if (Process32First(snap, &pe))
    {
        do {
            if (_stricmp(pe.szExeFile, name) == 0) { pid = pe.th32ProcessID; break; }
        } while (Process32Next(snap, &pe));
    }
    CloseHandle(snap);
    return pid;
}

static BOOL RemoteCall(HANDLE hProc, LPVOID fn, LPVOID arg, DWORD* result)
{
    HANDLE hThread = CreateRemoteThread(hProc, NULL, 0, (LPTHREAD_START_ROUTINE)fn, arg, 0, NULL);
    if (!hThread) return FALSE;
    WaitForSingleObject(hThread, 15000);
    DWORD code = 0;
    GetExitCodeThread(hThread, &code);
    CloseHandle(hThread);
    if (result) *result = code;
    return TRUE;
}

// Finds the base address of the loaded module inside the target process by file name.
// GetExitCodeThread returns only 32 bits, while HMODULE on x64 is 64 bits.
static BYTE* FindRemoteModule(DWORD pid, const char* dllPath)
{
    const char* base = strrchr(dllPath, '\\');
    base = base ? base + 1 : dllPath;

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return NULL;

    MODULEENTRY32 me;
    me.dwSize = sizeof(me);
    BYTE* result = NULL;
    if (Module32First(snap, &me))
    {
        do {
            if (_stricmp(me.szModule, base) == 0)
            {
                result = (BYTE*)me.modBaseAddr;
                break;
            }
        } while (Module32Next(snap, &me));
    }
    CloseHandle(snap);
    return result;
}

static int CopyStr(char* dst, size_t dstLen, const char* src)
{
    if (!dst || !dstLen) return -1;
    dst[0] = 0;
    if (!src) return 0;
    strncpy_s(dst, dstLen, src, _TRUNCATE);
    return 0;
}

static void ApplyPair(NH_CONFIG* cfg, const char* pair)
{
    const char* eq = strchr(pair, '=');
    if (!eq) return;
    size_t klen = (size_t)(eq - pair);
    const char* val = eq + 1;
    char key[64];
    if (klen >= sizeof(key)) return;
    memcpy(key, pair, klen);
    key[klen] = 0;

    if (_stricmp(key, "enabled") == 0) cfg->Enabled = (atoi(val) != 0);
    else if (_stricmp(key, "logdebug") == 0 || _stricmp(key, "debug") == 0) cfg->LogDebug = (atoi(val) != 0);
    else if (_stricmp(key, "rdns") == 0) cfg->RemoteDns = (atoi(val) != 0);
    else if (_stricmp(key, "udp") == 0) cfg->Udp = (atoi(val) != 0);
    else if (_stricmp(key, "tls") == 0) cfg->ProxyTls = (atoi(val) != 0);
    else if (_stricmp(key, "insecure") == 0) cfg->ProxyTlsInsecure = (atoi(val) != 0);
    else if (_stricmp(key, "bypass") == 0) cfg->BypassLocal = (atoi(val) != 0);
    else if (_stricmp(key, "logfallback") == 0 || _stricmp(key, "fallback") == 0) cfg->LogFallback = (atoi(val) != 0);
    else if (_stricmp(key, "fallbackdirect") == 0) cfg->FallbackDirect = (atoi(val) != 0);
    else if (_stricmp(key, "noproxy") == 0) CopyStr(cfg->NoProxy, sizeof(cfg->NoProxy), val);
    else if (_stricmp(key, "port") == 0) cfg->ProxyPort = atoi(val);
    else if (_stricmp(key, "host") == 0) CopyStr(cfg->ProxyHost, sizeof(cfg->ProxyHost), val);
    else if (_stricmp(key, "user") == 0) CopyStr(cfg->ProxyUser, sizeof(cfg->ProxyUser), val);
    else if (_stricmp(key, "pass") == 0) CopyStr(cfg->ProxyPass, sizeof(cfg->ProxyPass), val);
    else if (_stricmp(key, "log") == 0) CopyStr(cfg->LogPath, sizeof(cfg->LogPath), val);
    else if (_stricmp(key, "type") == 0)
    {
        if (_stricmp(val, "http") == 0) cfg->ProxyType = 1;
        else if (_stricmp(val, "https") == 0) { cfg->ProxyType = 2; cfg->ProxyTls = TRUE; }
        else cfg->ProxyType = 0;
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        printf("Usage: NetHookXXInject.exe <pid|name.exe> [dll_path] [key=value ...]\n"
            "  keys: enabled logdebug logfallback fallbackdirect noproxy rdns udp type tls insecure bypass host port user pass log\n"
            "  If no key=value pairs are given, the configuration is read from NetHook.ini\n"
            "  located next to the target process exe (read by the DLL itself).\n");
        return 1;
    }

    DWORD pid = (DWORD)atoi(argv[1]);
    if (pid == 0) pid = FindPidByName(argv[1]);
    if (pid == 0) { fprintf(stderr, "Process not found: %s\n", argv[1]); return 2; }

    char dllPath[MAX_PATH];
    int firstPair = 2;
    if (argc >= 3 && (strstr(argv[2], ".dll") || strchr(argv[2], '\\')))
    {
        lstrcpynA(dllPath, argv[2], MAX_PATH);
        firstPair = 3;
    }
    else
    {
        // By default use the DLL named after this injector: NetHook64Inject.exe -> NetHook64.dll,
        // otherwise look for NetHook.dll next to the injector.
        char dir[MAX_PATH], own[MAX_PATH], name[MAX_PATH], cand[MAX_PATH];
        GetModuleFileNameA(NULL, own, MAX_PATH);
        char* slash = strrchr(own, '\\');
        if (slash)
        {
            int dlen = (int)(slash - own) + 1;
            lstrcpynA(dir, own, dlen + 1);
            lstrcpynA(name, slash + 1, MAX_PATH);
        }
        else
        {
            lstrcpynA(dir, ".\\", MAX_PATH);
            lstrcpynA(name, own, MAX_PATH);
        }

        char* dot = strrchr(name, '.');
        if (dot) *dot = 0;
        size_t n = strlen(name);
        if (n > 6 && _stricmp(name + n - 6, "inject") == 0) name[n - 6] = 0;

        lstrcpynA(cand, dir, MAX_PATH);
        lstrcatA(cand, name);
        lstrcatA(cand, ".dll");
        if (GetFileAttributesA(cand) == INVALID_FILE_ATTRIBUTES)
        {
            lstrcpynA(cand, dir, MAX_PATH);
            lstrcatA(cand, "NetHook.dll");
        }
        lstrcpynA(dllPath, cand, MAX_PATH);
    }

    NH_CONFIG cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.size = sizeof(cfg);
    cfg.RemoteDns = TRUE;
    cfg.Udp = TRUE;
    cfg.BypassLocal = TRUE;
    cfg.LogFallback = TRUE;
    cfg.FallbackDirect = TRUE;
    cfg.ProxyPort = 1080;
    CopyStr(cfg.ProxyHost, sizeof(cfg.ProxyHost), "127.0.0.1");
    CopyStr(cfg.LogPath, sizeof(cfg.LogPath), "NetHook.log");

    for (int i = firstPair; i < argc; i++)
        ApplyPair(&cfg, argv[i]);

    HANDLE hProc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
        PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ, FALSE, pid);
    if (!hProc)
    {
        fprintf(stderr, "OpenProcess(%lu) failed: %lu\n", pid, GetLastError());
        return 3;
    }

    SIZE_T pathLen = strlen(dllPath) + 1;
    void* remotePath = VirtualAllocEx(hProc, NULL, pathLen, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remotePath)
    {
        fprintf(stderr, "VirtualAllocEx(path) failed: %lu\n", GetLastError());
        CloseHandle(hProc);
        return 4;
    }
    WriteProcessMemory(hProc, remotePath, dllPath, pathLen, NULL);

    HMODULE k32 = GetModuleHandleA("kernel32.dll");
    FARPROC loadLib = GetProcAddress(k32, "LoadLibraryA");
    DWORD remoteModule = 0;
    if (!RemoteCall(hProc, (LPVOID)loadLib, remotePath, &remoteModule) || remoteModule == 0)
    {
        fprintf(stderr, "LoadLibraryA in target failed (code 0x%lX)\n", remoteModule);
        VirtualFreeEx(hProc, remotePath, 0, MEM_RELEASE);
        CloseHandle(hProc);
        return 5;
    }
    VirtualFreeEx(hProc, remotePath, 0, MEM_RELEASE);

    BYTE* remoteBase = FindRemoteModule(pid, dllPath);
    if (!remoteBase)
    {
        fprintf(stderr, "NetHook module not found in target process\n");
        CloseHandle(hProc);
        return 6;
    }
    printf("remote base = %p\n", (void*)remoteBase);

    // No key=value pairs: do not push a config, the DLL reads
    // NetHook.ini next to the target process exe on load.
    if (firstPair >= argc)
    {
        CloseHandle(hProc);
        printf("Injected '%s' into pid %lu (config: NetHook.ini next to target exe)\n", dllPath, pid);
        return 0;
    }

    HMODULE local = LoadLibraryExA(dllPath, NULL, DONT_RESOLVE_DLL_REFERENCES);
    if (!local)
    {
        fprintf(stderr, "Cannot map %s locally: %lu\n", dllPath, GetLastError());
        CloseHandle(hProc);
        return 6;
    }

    FARPROC setCfg = GetProcAddress(local, "NH_SetConfig");
    FARPROC initFn = GetProcAddress(local, "NH_Init");
    if (!setCfg)
    {
        fprintf(stderr, "NH_SetConfig not exported\n");
        FreeLibrary(local);
        CloseHandle(hProc);
        return 7;
    }

    ULONG_PTR rvaSet = (ULONG_PTR)setCfg - (ULONG_PTR)local;
    ULONG_PTR rvaInit = initFn ? (ULONG_PTR)initFn - (ULONG_PTR)local : 0;
    FreeLibrary(local);

    void* remoteCfg = VirtualAllocEx(hProc, NULL, sizeof(cfg), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remoteCfg)
    {
        fprintf(stderr, "VirtualAllocEx(cfg) failed: %lu\n", GetLastError());
        CloseHandle(hProc);
        return 8;
    }
    if (!WriteProcessMemory(hProc, remoteCfg, &cfg, sizeof(cfg), NULL))
    {
        fprintf(stderr, "WriteProcessMemory(cfg) failed: %lu\n", GetLastError());
        VirtualFreeEx(hProc, remoteCfg, 0, MEM_RELEASE);
        CloseHandle(hProc);
        return 9;
    }

    DWORD res = 0;
    if (!RemoteCall(hProc, (LPVOID)(remoteBase + rvaSet), remoteCfg, &res))
    {
        fprintf(stderr, "NH_SetConfig call failed: %lu\n", GetLastError());
        VirtualFreeEx(hProc, remoteCfg, 0, MEM_RELEASE);
        CloseHandle(hProc);
        return 10;
    }
    printf("NH_SetConfig -> %lu\n", res);

    if (rvaInit)
    {
        DWORD resInit = 0;
        if (RemoteCall(hProc, (LPVOID)(remoteBase + rvaInit), NULL, &resInit))
            printf("NH_Init -> %lu\n", resInit);
        else
            fprintf(stderr, "NH_Init call failed: %lu\n", GetLastError());
    }

    VirtualFreeEx(hProc, remoteCfg, 0, MEM_RELEASE);
    CloseHandle(hProc);
    printf("Injected '%s' into pid %lu with config (enabled=%d type=%d %s:%d)\n",
        dllPath, pid, cfg.Enabled, cfg.ProxyType, cfg.ProxyHost, cfg.ProxyPort);
    return 0;
}








