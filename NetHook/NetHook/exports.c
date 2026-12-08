// Exported functions for external control.
#include "NetHook.h"

__declspec(dllexport) BOOL WINAPI NH_ReloadConfig(void)
{
    char iniPath[MAX_PATH];
    GetModuleFileNameA(NULL, iniPath, MAX_PATH);
    char* slash = strrchr(iniPath, '\\');
    if (slash) *slash = 0;
    lstrcatA(iniPath, "\\NetHook.ini");
    return NH_LoadConfig(iniPath);
}

__declspec(dllexport) BOOL WINAPI NH_IsEnabled(void)
{
    return cfg_enabled;
}

__declspec(dllexport) void WINAPI NH_SetEnabled(BOOL enabled)
{
    cfg_enabled = enabled ? TRUE : FALSE;
}

__declspec(dllexport) BOOL WINAPI NH_SetConfig(const NH_CONFIG* cfg)
{
    if (!cfg) return FALSE;
    NH_ApplyConfig(cfg);
    return TRUE;
}

__declspec(dllexport) BOOL WINAPI NH_GetConfig(NH_CONFIG* cfg)
{
    if (!cfg) return FALSE;
    memset(cfg, 0, sizeof(*cfg));
    cfg->size = sizeof(*cfg);
    cfg->Enabled = cfg_enabled;
    cfg->LogDebug = cfg_log_debug;
    cfg->RemoteDns = cfg_remote_dns;
    cfg->Udp = cfg_udp;
    cfg->ProxyTls = cfg_proxy_tls;
    cfg->ProxyTlsInsecure = cfg_proxy_tls_insecure;
    cfg->BypassLocal = cfg_bypass_local;
    cfg->LogFallback = cfg_log_fallback;
    cfg->FallbackDirect = cfg_fallback_direct;
    cfg->ProxyType = cfg_proxy_type;
    cfg->ProxyPort = cfg_proxy_port;
    lstrcpynA(cfg->ProxyHost, cfg_proxy_host, sizeof(cfg->ProxyHost));
    lstrcpynA(cfg->ProxyUser, cfg_proxy_user, sizeof(cfg->ProxyUser));
    lstrcpynA(cfg->ProxyPass, cfg_proxy_pass, sizeof(cfg->ProxyPass));
    lstrcpynA(cfg->LogPath, cfg_log_path, sizeof(cfg->LogPath));
    return TRUE;
}

__declspec(dllexport) BOOL WINAPI NH_Init(void)
{
    NH_DoInit();
    return g_nhInitDone ? TRUE : FALSE;
}

__declspec(dllexport) int WINAPI NH_GetProxyPort(void)
{
    return cfg_proxy_port;
}
