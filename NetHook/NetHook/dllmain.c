#include "NetHook.h"

static HMODULE g_ws2 = NULL;
volatile LONG g_nhInitDone = 0;
volatile LONG g_nhInitFailed = 0;

void NH_TableInit(void);
void NH_TableShutdown(void);
void NH_HooksBindOriginals(void);

int  WSAAPI Hook_connect(SOCKET, const struct sockaddr*, int);
int  WSAAPI Hook_WSAConnect(SOCKET, const struct sockaddr*, int, LPWSABUF, LPWSABUF, LPQOS, LPQOS);
int  WSAAPI Hook_send(SOCKET, const char*, int, int);
int  WSAAPI Hook_recv(SOCKET, char*, int, int);
int  WSAAPI Hook_sendto(SOCKET, const char*, int, int, const struct sockaddr*, int);
int  WSAAPI Hook_recvfrom(SOCKET, char*, int, int, struct sockaddr*, int*);
int  WSAAPI Hook_closesocket(SOCKET);
int  WSAAPI Hook_shutdown(SOCKET, int);
int  WSAAPI Hook_select(int, fd_set*, fd_set*, fd_set*, const struct timeval*);
int  WSAAPI Hook_WSASend(SOCKET, LPWSABUF, DWORD, LPDWORD, DWORD, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE);
int  WSAAPI Hook_WSARecv(SOCKET, LPWSABUF, DWORD, LPDWORD, LPDWORD, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE);
int  WSAAPI Hook_WSASendTo(SOCKET, LPWSABUF, DWORD, LPDWORD, DWORD, const struct sockaddr*, int, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE);
int  WSAAPI Hook_WSARecvFrom(SOCKET, LPWSABUF, DWORD, LPDWORD, LPDWORD, struct sockaddr*, LPINT, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE);
BOOL WSAAPI Hook_WSAGetOverlappedResult(SOCKET, LPWSAOVERLAPPED, LPDWORD, BOOL, LPDWORD);
int  WSAAPI Hook_getaddrinfo(PCSTR, PCSTR, const ADDRINFOA*, PADDRINFOA*);
int  WSAAPI Hook_GetAddrInfoW(PCWSTR, PCWSTR, const ADDRINFOW*, PADDRINFOW*);
int  WSAAPI Hook_setsockopt(SOCKET, int, int, const char*, int);
int  WSAAPI Hook_getsockopt(SOCKET, int, int, char*, int*);
int  WSAAPI Hook_ioctlsocket(SOCKET, long, u_long*);
int  WSAAPI Hook_WSAIoctl(SOCKET, DWORD, LPVOID, DWORD, LPVOID, DWORD, LPDWORD, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE);
int  WSAAPI Hook_WSAEventSelect(SOCKET, WSAEVENT, long);
int  WSAAPI Hook_WSAAsyncSelect(SOCKET, HWND, u_int, long);
int  WSAAPI Hook_WSAEnumNetworkEvents(SOCKET, WSAEVENT, LPWSANETWORKEVENTS);
int  WSAAPI Hook_getpeername(SOCKET, struct sockaddr*, int*);

typedef int (WSAAPI *FnGetpeernameT)(SOCKET, struct sockaddr*, int*);
extern FnGetpeernameT Real_getpeername;

typedef struct
{
    const char* name;
    LPVOID detour;
    LPVOID* original;
} HookSpec;

static HookSpec g_specs[] =
{
    { "connect",              (LPVOID)Hook_connect,              (LPVOID*)&Real_connect },
    { "WSAConnect",           (LPVOID)Hook_WSAConnect,           (LPVOID*)&Real_WSAConnect },
    { "send",                 (LPVOID)Hook_send,                 (LPVOID*)&Real_send },
    { "recv",                 (LPVOID)Hook_recv,                 (LPVOID*)&Real_recv },
    { "sendto",               (LPVOID)Hook_sendto,               (LPVOID*)&Real_sendto },
    { "recvfrom",             (LPVOID)Hook_recvfrom,             (LPVOID*)&Real_recvfrom },
    { "closesocket",          (LPVOID)Hook_closesocket,          (LPVOID*)&Real_closesocket },
    { "shutdown",             (LPVOID)Hook_shutdown,             (LPVOID*)&Real_shutdown },
    { "select",               (LPVOID)Hook_select,               (LPVOID*)&Real_select },
    { "WSASend",              (LPVOID)Hook_WSASend,              (LPVOID*)&Real_WSASend },
    { "WSARecv",              (LPVOID)Hook_WSARecv,              (LPVOID*)&Real_WSARecv },
    { "WSASendTo",            (LPVOID)Hook_WSASendTo,            (LPVOID*)&Real_WSASendTo },
    { "WSARecvFrom",          (LPVOID)Hook_WSARecvFrom,          (LPVOID*)&Real_WSARecvFrom },
    { "WSAGetOverlappedResult", (LPVOID)Hook_WSAGetOverlappedResult, (LPVOID*)&Real_WSAGetOverlappedResult },
    { "getaddrinfo",          (LPVOID)Hook_getaddrinfo,          (LPVOID*)&Real_getaddrinfo },
    { "GetAddrInfoW",         (LPVOID)Hook_GetAddrInfoW,         (LPVOID*)&Real_GetAddrInfoW },
    { "setsockopt",           (LPVOID)Hook_setsockopt,           (LPVOID*)&Real_setsockopt },
    { "getsockopt",           (LPVOID)Hook_getsockopt,           (LPVOID*)&Real_getsockopt },
    { "ioctlsocket",          (LPVOID)Hook_ioctlsocket,          (LPVOID*)&Real_ioctlsocket },
    { "WSAIoctl",             (LPVOID)Hook_WSAIoctl,             (LPVOID*)&Real_WSAIoctl },
    { "WSAEventSelect",       (LPVOID)Hook_WSAEventSelect,       (LPVOID*)&Real_WSAEventSelect },
    { "WSAAsyncSelect",       (LPVOID)Hook_WSAAsyncSelect,       (LPVOID*)&Real_WSAAsyncSelect },
    { "WSAEnumNetworkEvents", (LPVOID)Hook_WSAEnumNetworkEvents, (LPVOID*)&Real_WSAEnumNetworkEvents },
    { "getpeername",          (LPVOID)Hook_getpeername,          (LPVOID*)&Real_getpeername },
};

void NH_DoInit(void)
{
    static volatile LONG installing = 0;
    static volatile LONG hooksCreated = 0;
    static volatile LONG hooksEnabled = 0;
    static volatile LONG mhInited = 0;

    if (hooksEnabled) return;
    if (InterlockedCompareExchange(&installing, 1, 0) != 0)
    {
        for (int i = 0; i < 200 && !hooksEnabled; i++) Sleep(10);
        return;
    }

    if (!g_ws2)
    {
        g_ws2 = LoadLibraryA("ws2_32.dll");
    }
    if (!g_ws2)
    {
        g_nhInitFailed = 1;
        InterlockedExchange(&g_nhInitDone, 1);
        InterlockedExchange(&installing, 0);
        return;
    }

    if (!cfg_explicit)
    {
        char iniPath[MAX_PATH];
        GetModuleFileNameA(NULL, iniPath, MAX_PATH);
        char* slash = strrchr(iniPath, '\\');
        if (slash) *slash = 0;
        lstrcatA(iniPath, "\\NetHook.ini");
        NH_LoadConfig(iniPath);
    }

    if (!cfg_enabled)
    {
        InterlockedExchange(&g_nhInitDone, 1);
        InterlockedExchange(&installing, 0);
        return;
    }

    NH_HooksBindOriginals();

    if (!mhInited)
    {
        if (MH_Initialize() != MH_OK)
        {
            g_nhInitFailed = 1;
            InterlockedExchange(&g_nhInitDone, 1);
            InterlockedExchange(&installing, 0);
            return;
        }
        mhInited = 1;
    }

    int installed = 0;
    int n = (int)(sizeof(g_specs) / sizeof(g_specs[0]));

    if (!hooksCreated)
    {
        for (int i = 0; i < n; i++)
        {
            LPVOID target = (LPVOID)GetProcAddress(g_ws2, g_specs[i].name);
            if (!target) continue;

            if (g_specs[i].original)
            {
                *(g_specs[i].original) = target;
                if (MH_CreateHook(target, g_specs[i].detour, g_specs[i].original) == MH_OK)
                    installed++;
                else
                    NH_Debug("hook create failed: %s", g_specs[i].name);
            }
            else
            {
                LPVOID orig = NULL;
                if (MH_CreateHook(target, g_specs[i].detour, &orig) == MH_OK)
                    installed++;
                else
                    NH_Debug("hook create failed: %s", g_specs[i].name);
            }
        }
        hooksCreated = 1;
    }

    if (MH_EnableHook(MH_ALL_HOOKS) != MH_OK)
    {
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
        mhInited = 0;
        hooksCreated = 0;
        g_nhInitFailed = 1;
        InterlockedExchange(&g_nhInitDone, 1);
        InterlockedExchange(&installing, 0);
        return;
    }

    NH_TableInit();
    hooksEnabled = 1;
    InterlockedExchange(&g_nhInitDone, 1);
    InterlockedExchange(&installing, 0);
    NH_Log("NetHook initialized (pid=%lu) hooks=%d host=%s:%d type=%s remoteDns=%d udp=%d",
        GetCurrentProcessId(), installed, cfg_proxy_host, cfg_proxy_port,
        cfg_proxy_type == 1 ? "HTTP" : "SOCKS5", cfg_remote_dns, cfg_udp);
}

static DWORD WINAPI InitThread(LPVOID param)
{
    (void)param;
    NH_DoInit();
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID lpReserved)
{
    (void)lpReserved;
    switch (reason)
    {
    case DLL_PROCESS_ATTACH:
        DisableThreadLibraryCalls(hModule);
        if (!g_nhInitDone && !g_nhInitFailed)
        {
            HANDLE t = CreateThread(NULL, 0, InitThread, NULL, 0, NULL);
            if (t) CloseHandle(t);
            for (int i = 0; i < 100 && !g_nhInitDone && !g_nhInitFailed; i++)
                Sleep(30);
        }
        break;
    case DLL_PROCESS_DETACH:
        if (g_nhInitDone)
        {
            MH_DisableHook(MH_ALL_HOOKS);
            MH_Uninitialize();
            NH_TableShutdown();
        }
        break;
    }
    return TRUE;
}

