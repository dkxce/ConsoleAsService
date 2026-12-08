#pragma once

#include <windows.h>

// Shared NetHook configuration structure (used by both the DLL and the injector).
// IMPORTANT: the field order must match NH_CONFIG in NetHook.h.
typedef struct NH_CONFIG
{
    DWORD size;
    BOOL  Enabled;
    BOOL  LogDebug;
    BOOL  RemoteDns;
    BOOL  Udp;
    BOOL  ProxyTls;
    BOOL  ProxyTlsInsecure;
    BOOL  BypassLocal;      // TRUE = do not proxy loopback
    BOOL  LogFallback;      // TRUE = log proxy/fallback failures
    BOOL  FallbackDirect;   // TRUE = go direct when the proxy fails, FALSE = block
    int   ProxyType;        // 0 = SOCKS5, 1 = HTTP CONNECT, 2 = HTTPS (HTTP over TLS)
    int   ProxyPort;
    char  ProxyHost[256];
    char  ProxyUser[128];
    char  ProxyPass[128];
    char  LogPath[MAX_PATH];   // log file path; supports [DATE]
    char  NoProxy[512];        // comma-separated addresses/subnets: 192.168.1.0/24,10.0.0.5
} NH_CONFIG;

typedef BOOL (WINAPI *FnNH_SetConfig)(const NH_CONFIG* cfg);
typedef BOOL (WINAPI *FnNH_Init)(void);
typedef BOOL (WINAPI *FnNH_GetConfig)(NH_CONFIG* cfg);
