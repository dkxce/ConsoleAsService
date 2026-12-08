#include "NetHook.h"
#include <time.h>

BOOL cfg_enabled = FALSE;
BOOL cfg_log_debug = FALSE;
BOOL cfg_log_enabled = TRUE;
BOOL cfg_remote_dns = TRUE;
BOOL cfg_udp = TRUE;
BOOL cfg_proxy_tls = FALSE;
BOOL cfg_proxy_tls_insecure = FALSE;
BOOL cfg_bypass_local = TRUE;
BOOL cfg_log_fallback = TRUE;
BOOL cfg_fallback_direct = TRUE;
int  cfg_proxy_type = 0;
char cfg_proxy_host[256] = "127.0.0.1";
int  cfg_proxy_port = 1080;
char cfg_proxy_user[128] = "";
char cfg_proxy_pass[128] = "";
char cfg_log_path[MAX_PATH] = "NetHook.log";

FnConnect Real_connect = NULL;
FnWSAConnect Real_WSAConnect = NULL;
FnClosesocket Real_closesocket = NULL;
FnSend Real_send = NULL;
FnRecv Real_recv = NULL;
FnSendTo Real_sendto = NULL;
FnRecvFrom Real_recvfrom = NULL;
FnShutdown Real_shutdown = NULL;
FnSelect Real_select = NULL;
FnWSASend Real_WSASend = NULL;
FnWSARecv Real_WSARecv = NULL;
FnWSASendTo Real_WSASendTo = NULL;
FnWSARecvFrom Real_WSARecvFrom = NULL;
FnWSAGetOverlappedResult Real_WSAGetOverlappedResult = NULL;
FnGetAddrInfoA Real_getaddrinfo = NULL;
FnGetAddrInfoW Real_GetAddrInfoW = NULL;
FnSetsockopt Real_setsockopt = NULL;
FnGetsockopt Real_getsockopt = NULL;
FnIoctlsocket Real_ioctlsocket = NULL;
FnWSAIoctl Real_WSAIoctl = NULL;
FnWSAEventSelect Real_WSAEventSelect = NULL;
FnWSAAsyncSelect Real_WSAAsyncSelect = NULL;
FnWSAEnumNetworkEvents Real_WSAEnumNetworkEvents = NULL;

static void ExpandDate(const char* src, char* dst, int dstLen)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    char date[16];
    _snprintf_s(date, sizeof(date), _TRUNCATE, "%04d%02d%02d", st.wYear, st.wMonth, st.wDay);

    int o = 0;
    const char* p = src;
    while (*p && o < dstLen - 1)
    {
        if (_strnicmp(p, "[DATE]", 6) == 0 || _strnicmp(p, "[DATA]", 6) == 0)
        {
            int dl = (int)strlen(date);
            if (o + dl >= dstLen) break;
            memcpy(dst + o, date, dl);
            o += dl;
            p += 6;
            continue;
        }
        dst[o++] = *p++;
    }
    dst[o] = 0;
}

static void EnsureParentDir(const char* filePath)
{
    char dir[MAX_PATH];
    lstrcpynA(dir, filePath, MAX_PATH);
    char* slash = strrchr(dir, '\\');
    if (!slash) return;
    *slash = 0;

    if (dir[1] == ':' && (dir[2] == '\\' || dir[2] == 0))
    {
        for (char* p = dir + 3; *p; p++)
        {
            if (*p == '\\')
            {
                *p = 0;
                CreateDirectoryA(dir, NULL);
                *p = '\\';
            }
        }
    }
    CreateDirectoryA(dir, NULL);
}

static void BuildLogPath(char* out, int outLen)
{
    char full[MAX_PATH];

    if (cfg_log_path[0] == '\\' || (cfg_log_path[0] && cfg_log_path[1] == ':'))
    {
        lstrcpynA(full, cfg_log_path, MAX_PATH);
    }
    else
    {
        char exe[MAX_PATH];
        GetModuleFileNameA(NULL, exe, MAX_PATH);
        char* slash = strrchr(exe, '\\');
        if (slash) *slash = 0;
        _snprintf_s(full, sizeof(full), _TRUNCATE, "%s\\%s", exe, cfg_log_path);
    }

    ExpandDate(full, out, outLen);
}

void NH_Log(const char* fmt, ...)
{
    if (!cfg_log_enabled || !cfg_log_path[0]) return;
    char path[MAX_PATH];
    BuildLogPath(path, MAX_PATH);
    EnsureParentDir(path);
    FILE* f = fopen(path, "a");
    if (!f) return;
    time_t t = time(NULL);
    struct tm tmv;
    localtime_s(&tmv, &t);
    fprintf(f, "[%02d:%02d:%02d %04d-%02d-%02d]",
        tmv.tm_hour, tmv.tm_min, tmv.tm_sec, tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday);
    va_list args;
    va_start(args, fmt);
    vfprintf(f, fmt, args);
    va_end(args);
    fprintf(f, "\n");
    fclose(f);
}

void NH_Fallback(const char* fmt, ...)
{
    if (!cfg_log_fallback) return;
    char tmp[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, args);
    va_end(args);
    NH_Log("%s", tmp);
}

void NH_Debug(const char* fmt, ...)
{
    if (!cfg_log_debug) return;
    char tmp[2048];
    va_list args;
    va_start(args, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, args);
    va_end(args);
    NH_Log("%s", tmp);
}

int NH_SockAddrToString(const struct sockaddr* sa, char* buf, int bufLen)
{
    if (!sa || !buf || bufLen <= 0) return -1;
    buf[0] = 0;
    if (sa->sa_family == AF_INET)
    {
        const struct sockaddr_in* si = (const struct sockaddr_in*)sa;
        char ip[INET_ADDRSTRLEN] = "";
        InetNtopA(AF_INET, (void*)&si->sin_addr, ip, sizeof(ip));
        _snprintf_s(buf, bufLen, _TRUNCATE, "%s:%d", ip, ntohs(si->sin_port));
        return 0;
    }
    if (sa->sa_family == AF_INET6)
    {
        const struct sockaddr_in6* si6 = (const struct sockaddr_in6*)sa;
        char ip[INET6_ADDRSTRLEN] = "";
        InetNtopA(AF_INET6, (void*)&si6->sin6_addr, ip, sizeof(ip));
        _snprintf_s(buf, bufLen, _TRUNCATE, "[%s]:%d", ip, ntohs(si6->sin6_port));
        return 0;
    }
    return -1;
}

BOOL NH_SockAddrIsIpLiteral(const struct sockaddr* sa)
{
    (void)sa;
    return TRUE;
}

static SOCKET OpenTcpProxy(void)
{
    ADDRINFOA hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    char portstr[16];
    _snprintf_s(portstr, sizeof(portstr), _TRUNCATE, "%d", cfg_proxy_port);

    ADDRINFOA* res = NULL;
    if (Real_getaddrinfo(cfg_proxy_host, portstr, &hints, &res) != 0 || !res)
        return INVALID_SOCKET;

    SOCKET s = INVALID_SOCKET;
    for (ADDRINFOA* p = res; p; p = p->ai_next)
    {
        s = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (s == INVALID_SOCKET) continue;
        if (Real_connect(s, p->ai_addr, (int)p->ai_addrlen) == 0) break;
        Real_closesocket(s);
        s = INVALID_SOCKET;
    }
    FreeAddrInfoA(res);
    return s;
}

typedef struct ProxyConn
{
    SOCKET s;
    TlsConn* tls;
} ProxyConn;

static int SendAllRaw(SOCKET s, const char* data, int len)
{
    int sent = 0;
    while (sent < len)
    {
        int n = Real_send(s, data + sent, len - sent, 0);
        if (n == SOCKET_ERROR)
        {
            int e = WSAGetLastError();
            if (e == WSAEWOULDBLOCK || e == WSAEINTR) continue;
            return -1;
        }
        sent += n;
    }
    return sent;
}

static int PxSend(ProxyConn* c, const char* data, int len)
{
    if (c->tls) return NH_TlsSend(c->tls, data, len);
    return SendAllRaw(c->s, data, len);
}

static int PxRecvAll(ProxyConn* c, char* buf, int len, int timeout_ms)
{
    DWORD to = timeout_ms > 0 ? (DWORD)timeout_ms : 5000;
    Real_setsockopt(c->s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&to, sizeof(to));
    int got = 0;
    while (got < len)
    {
        int n = c->tls ? NH_TlsRecv(c->tls, buf + got, len - got)
                       : Real_recv(c->s, buf + got, len - got, 0);
        if (n > 0) { got += n; continue; }
        if (n == 0) break;
        int e = WSAGetLastError();
        if (e == WSAEWOULDBLOCK || e == WSAEINTR) continue;
        break;
    }
    return got;
}

static int Socks5Auth(ProxyConn* c)
{
    char buf[512];
    int len = 0;

    buf[len++] = 5;
    if (cfg_proxy_user[0])
    {
        buf[len++] = 2;
        buf[len++] = 0;
        buf[len++] = 2;
    }
    else
    {
        buf[len++] = 1;
        buf[len++] = 0;
    }

    if (PxSend(c, buf, len) != len) return -1;
    if (PxRecvAll(c, buf, 2, 5000) != 2) return -1;
    if (buf[0] != 5 || buf[1] == 0xff) return -1;

    if (buf[1] == 2)
    {
        size_t ul = strlen(cfg_proxy_user);
        size_t pl = strlen(cfg_proxy_pass);
        if (ul > 255 || pl > 255) return -1;
        len = 0;
        buf[len++] = 1;
        buf[len++] = (char)ul;
        memcpy(buf + len, cfg_proxy_user, ul); len += (int)ul;
        buf[len++] = (char)pl;
        memcpy(buf + len, cfg_proxy_pass, pl); len += (int)pl;
        if (PxSend(c, buf, len) != len) return -1;
        if (PxRecvAll(c, buf, 2, 5000) != 2 || buf[1] != 0) return -1;
    }
    return 0;
}

static int BuildSocks5Target(char* buf, int len, const struct sockaddr* target, const char* hostName)
{
    buf[len++] = 5;
    buf[len++] = 1;
    buf[len++] = 0;

    if (hostName && hostName[0])
    {
        size_t hl = strlen(hostName);
        if (hl > 255) return -1;
        buf[len++] = 3;
        buf[len++] = (char)hl;
        memcpy(buf + len, hostName, hl); len += (int)hl;
        int port = 0;
        if (target->sa_family == AF_INET) port = ntohs(((const struct sockaddr_in*)target)->sin_port);
        else if (target->sa_family == AF_INET6) port = ntohs(((const struct sockaddr_in6*)target)->sin6_port);
        buf[len++] = (char)((port >> 8) & 0xFF);
        buf[len++] = (char)(port & 0xFF);
        return len;
    }

    if (target->sa_family == AF_INET)
    {
        const struct sockaddr_in* si = (const struct sockaddr_in*)target;
        buf[len++] = 1;
        memcpy(buf + len, &si->sin_addr, 4); len += 4;
        memcpy(buf + len, &si->sin_port, 2); len += 2;
        return len;
    }
    if (target->sa_family == AF_INET6)
    {
        const struct sockaddr_in6* si6 = (const struct sockaddr_in6*)target;
        buf[len++] = 4;
        memcpy(buf + len, &si6->sin6_addr, 16); len += 16;
        memcpy(buf + len, &si6->sin6_port, 2); len += 2;
        return len;
    }
    return -1;
}

static int ReadSocks5Reply(ProxyConn* c, struct sockaddr_storage* outAddr, int* outLen)
{
    char buf[300];
    if (PxRecvAll(c, buf, 4, 5000) != 4) return -1;
    if (buf[0] != 5 || buf[1] != 0) return -1;
    int atyp = buf[3];
    int addrLen;
    if (atyp == 1) addrLen = 4;
    else if (atyp == 4) addrLen = 16;
    else if (atyp == 3)
    {
        if (PxRecvAll(c, buf, 1, 5000) != 1) return -1;
        addrLen = (unsigned char)buf[0];
    }
    else return -1;

    if (PxRecvAll(c, buf, addrLen + 2, 5000) != addrLen + 2) return -1;

    if (outAddr && outLen)
    {
        memset(outAddr, 0, sizeof(*outAddr));
        if (atyp == 1)
        {
            struct sockaddr_in* si = (struct sockaddr_in*)outAddr;
            si->sin_family = AF_INET;
            memcpy(&si->sin_addr, buf, 4);
            memcpy(&si->sin_port, buf + 4, 2);
            *outLen = sizeof(struct sockaddr_in);
        }
        else if (atyp == 4)
        {
            struct sockaddr_in6* si6 = (struct sockaddr_in6*)outAddr;
            si6->sin6_family = AF_INET6;
            memcpy(&si6->sin6_addr, buf, 16);
            memcpy(&si6->sin6_port, buf + 16, 2);
            *outLen = sizeof(struct sockaddr_in6);
        }
        else
        {
            *outLen = 0;
        }
    }
    return 0;
}

static int HttpConnectHandshake(ProxyConn* c, const struct sockaddr* target, const char* hostName)
{
    char host[512];
    if (hostName && hostName[0])
    {
        int port = 0;
        if (target->sa_family == AF_INET) port = ntohs(((const struct sockaddr_in*)target)->sin_port);
        else if (target->sa_family == AF_INET6) port = ntohs(((const struct sockaddr_in6*)target)->sin6_port);
        _snprintf_s(host, sizeof(host), _TRUNCATE, "%s:%d", hostName, port);
    }
    else
    {
        NH_SockAddrToString(target, host, sizeof(host));
    }

    char req[1200];
    int len = _snprintf_s(req, sizeof(req), _TRUNCATE,
        "CONNECT %s HTTP/1.1\r\nHost: %s\r\n", host, host);
    if (cfg_proxy_user[0])
    {
        char pair[512];
        _snprintf_s(pair, sizeof(pair), _TRUNCATE, "%s:%s", cfg_proxy_user, cfg_proxy_pass);
        DWORD blen = (DWORD)strlen(pair);
        char b64[512] = "";
        DWORD outLen = sizeof(b64);
        CryptBinaryToStringA((const BYTE*)pair, blen, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, b64, &outLen);
        len += _snprintf_s(req + len, sizeof(req) - len, _TRUNCATE,
            "Proxy-Authorization: Basic %s\r\n", b64);
    }
    len += _snprintf_s(req + len, sizeof(req) - len, _TRUNCATE, "\r\n");

    if (PxSend(c, req, len) != len) return -1;

    char resp[4096];
    int total = 0;
    while (total < (int)sizeof(resp) - 1)
    {
        int n = c->tls ? NH_TlsRecv(c->tls, resp + total, (int)sizeof(resp) - 1 - total)
                       : Real_recv(c->s, resp + total, (int)sizeof(resp) - 1 - total, 0);
        if (n <= 0) return -1;
        total += n;
        resp[total] = 0;
        if (strstr(resp, "\r\n\r\n")) break;
    }
    resp[total] = 0;
    NH_Debug("HTTP CONNECT response: %s", resp);
    return (strncmp(resp, "HTTP/1.1 200", 12) == 0 || strncmp(resp, "HTTP/1.0 200", 12) == 0 ||
            strncmp(resp, "HTTP/1.1 2", 10) == 0 || strncmp(resp, "HTTP/1.0 2", 10) == 0) ? 0 : -1;
}

SOCKET NH_ConnectViaProxy2(const struct sockaddr* target, const char* hostName, TlsConn** outTls)
{
    if (outTls) *outTls = NULL;
    if (!target) return INVALID_SOCKET;

    SOCKET s = OpenTcpProxy();
    if (s == INVALID_SOCKET)
    {
        NH_Fallback("Cannot connect to proxy %s:%d (err=%d)", cfg_proxy_host, cfg_proxy_port, WSAGetLastError());
        return INVALID_SOCKET;
    }

    ProxyConn c;
    c.s = s;
    c.tls = NULL;

    if (cfg_proxy_tls)
    {
        TlsConn* t = NH_TlsCreate(s);
        if (!t)
        {
            Real_closesocket(s);
            return INVALID_SOCKET;
        }
        if (!NH_TlsHandshake(t, cfg_proxy_host, cfg_proxy_tls_insecure))
        {
            NH_Fallback("TLS handshake with proxy %s:%d failed", cfg_proxy_host, cfg_proxy_port);
            NH_TlsFree(t);
            Real_closesocket(s);
            return INVALID_SOCKET;
        }
        c.tls = t;
        NH_Debug("TLS to proxy established");
    }

    int rc;
    if (cfg_proxy_type == 1)
    {
        rc = HttpConnectHandshake(&c, target, hostName);
    }
    else
    {
        rc = Socks5Auth(&c);
        if (rc == 0)
        {
            char buf[512];
            int len = BuildSocks5Target(buf, 0, target, hostName);
            if (len <= 0) rc = -1;
            else if (PxSend(&c, buf, len) != len) rc = -1;
            else rc = ReadSocks5Reply(&c, NULL, NULL);
        }
    }

    if (rc != 0)
    {
        NH_Debug("proxy handshake failed (%s)", cfg_proxy_type == 1 ? "HTTP" : "SOCKS5");
        if (c.tls) NH_TlsFree(c.tls);
        Real_closesocket(s);
        return INVALID_SOCKET;
    }

    if (outTls) *outTls = c.tls;
    return s;
}
SOCKET NH_UdpAssociate(const char* hostName, const struct sockaddr* target,
    struct sockaddr_storage* relay, int* relayLen, SOCKET* ctrl)
{
    (void)hostName;
    (void)target;
    if (!cfg_udp) return INVALID_SOCKET;
    if (cfg_proxy_type == 1) return INVALID_SOCKET;

    SOCKET c = OpenTcpProxy();
    if (c == INVALID_SOCKET) return INVALID_SOCKET;

    ProxyConn pc;
    pc.s = c;
    pc.tls = NULL;
    if (Socks5Auth(&pc) != 0)
    {
        Real_closesocket(c);
        return INVALID_SOCKET;
    }

    char req[10];
    int len = 0;
    req[len++] = 5;
    req[len++] = 3;
    req[len++] = 0;
    req[len++] = 1;
    req[len++] = 0; req[len++] = 0; req[len++] = 0; req[len++] = 0;
    req[len++] = 0; req[len++] = 0;

    if (PxSend(&pc, req, len) != len)
    {
        Real_closesocket(c);
        return INVALID_SOCKET;
    }

    struct sockaddr_storage bnd;
    int bndLen = 0;
    if (ReadSocks5Reply(&pc, &bnd, &bndLen) != 0 || bndLen == 0)
    {
        Real_closesocket(c);
        return INVALID_SOCKET;
    }

    if (bnd.ss_family == AF_INET)
    {
        struct sockaddr_in* si = (struct sockaddr_in*)&bnd;
        if (si->sin_addr.s_addr == 0)
            si->sin_addr.s_addr = inet_addr(cfg_proxy_host);
    }
    else if (bnd.ss_family == AF_INET6)
    {
        struct sockaddr_in6* si6 = (struct sockaddr_in6*)&bnd;
        static const BYTE zero16[16] = { 0 };
        if (memcmp(&si6->sin6_addr, zero16, 16) == 0)
            InetPtonA(AF_INET6, cfg_proxy_host, &si6->sin6_addr);
    }

    SOCKET u = socket(bnd.ss_family, SOCK_DGRAM, IPPROTO_UDP);
    if (u == INVALID_SOCKET)
    {
        Real_closesocket(c);
        return INVALID_SOCKET;
    }
    if (Real_connect(u, (struct sockaddr*)&bnd, bndLen) != 0)
    {
        Real_closesocket(u);
        Real_closesocket(c);
        return INVALID_SOCKET;
    }

    if (relay) memcpy(relay, &bnd, sizeof(bnd));
    if (relayLen) *relayLen = bndLen;
    if (ctrl) *ctrl = c;
    return u;
}

static struct {
    char host[256];
    DWORD ip;
    BOOL used;
} g_fake[NH_MAX_FAKE];
static CRITICAL_SECTION g_fakeCs;
static volatile LONG g_fakeInit = 0;
static DWORD g_fakeSeq = 0;

static void FakeInit(void)
{
    if (InterlockedCompareExchange(&g_fakeInit, 1, 0) == 0)
    {
        InitializeCriticalSection(&g_fakeCs);
        memset(g_fake, 0, sizeof(g_fake));
    }
}

BOOL NH_FakeDnsAdd(const char* host, DWORD ipNetOrder)
{
    if (!host || !host[0]) return FALSE;
    FakeInit();
    EnterCriticalSection(&g_fakeCs);
    for (int i = 0; i < NH_MAX_FAKE; i++)
    {
        if (g_fake[i].used && g_fake[i].ip == ipNetOrder)
        {
            lstrcpynA(g_fake[i].host, host, sizeof(g_fake[i].host));
            LeaveCriticalSection(&g_fakeCs);
            return TRUE;
        }
    }
    for (int i = 0; i < NH_MAX_FAKE; i++)
    {
        if (!g_fake[i].used)
        {
            g_fake[i].used = TRUE;
            g_fake[i].ip = ipNetOrder;
            lstrcpynA(g_fake[i].host, host, sizeof(g_fake[i].host));
            LeaveCriticalSection(&g_fakeCs);
            return TRUE;
        }
    }
    LeaveCriticalSection(&g_fakeCs);
    return FALSE;
}

BOOL NH_FakeDnsLookup(DWORD ipNetOrder, char* host, int hostLen)
{
    if (!host || hostLen <= 0) return FALSE;
    FakeInit();
    EnterCriticalSection(&g_fakeCs);
    for (int i = 0; i < NH_MAX_FAKE; i++)
    {
        if (g_fake[i].used && g_fake[i].ip == ipNetOrder)
        {
            lstrcpynA(host, g_fake[i].host, hostLen);
            LeaveCriticalSection(&g_fakeCs);
            return TRUE;
        }
    }
    LeaveCriticalSection(&g_fakeCs);
    return FALSE;
}

BOOL cfg_explicit = FALSE;

void NH_ApplyConfig(const NH_CONFIG* c)
{
    if (!c) return;
    DWORD sz = c->size ? c->size : (DWORD)sizeof(NH_CONFIG);

    NH_CONFIG tmp;
    memset(&tmp, 0, sizeof(tmp));
    memcpy(&tmp, c, sz < sizeof(NH_CONFIG) ? sz : sizeof(NH_CONFIG));
    c = &tmp;

    cfg_explicit = TRUE;

    cfg_enabled = c->Enabled ? TRUE : FALSE;
    cfg_log_debug = c->LogDebug ? TRUE : FALSE;
    cfg_remote_dns = c->RemoteDns ? TRUE : FALSE;
    cfg_udp = c->Udp ? TRUE : FALSE;
    cfg_proxy_tls = c->ProxyTls ? TRUE : FALSE;
    cfg_proxy_tls_insecure = c->ProxyTlsInsecure ? TRUE : FALSE;
    cfg_bypass_local = c->BypassLocal ? TRUE : FALSE;
    cfg_log_fallback = c->LogFallback ? TRUE : FALSE;
    cfg_fallback_direct = c->FallbackDirect ? TRUE : FALSE;
    ParseNoProxy(c->NoProxy);
    cfg_proxy_type = (c->ProxyType == 1 || c->ProxyType == 2) ? 1 : 0;
    if (c->ProxyType == 2) cfg_proxy_tls = TRUE;
    if (c->ProxyPort > 0 && c->ProxyPort < 65536) cfg_proxy_port = c->ProxyPort;

    if (sz >= offsetof(NH_CONFIG, ProxyHost) + 1)
        lstrcpynA(cfg_proxy_host, c->ProxyHost, sizeof(cfg_proxy_host));
    if (sz >= offsetof(NH_CONFIG, ProxyUser) + 1)
        lstrcpynA(cfg_proxy_user, c->ProxyUser, sizeof(cfg_proxy_user));
    if (sz >= offsetof(NH_CONFIG, ProxyPass) + 1)
        lstrcpynA(cfg_proxy_pass, c->ProxyPass, sizeof(cfg_proxy_pass));
    if (sz >= offsetof(NH_CONFIG, LogPath) + 1 && c->LogPath[0])
        lstrcpynA(cfg_log_path, c->LogPath, sizeof(cfg_log_path));

    NH_Log("Config set: enabled=%d remoteDns=%d udp=%d type=%s host=%s:%d",
        cfg_enabled, cfg_remote_dns, cfg_udp,
        cfg_proxy_type == 1 ? "HTTP" : "SOCKS5", cfg_proxy_host, cfg_proxy_port);
}

DWORD NH_FakeDnsNextIp(void)
{
    DWORD n = InterlockedIncrement(&g_fakeSeq);
    return htonl(NH_FAKE_BASE + n);
}

static BOOL IsIpLiteral(const char* s)
{
    if (!s || !s[0]) return FALSE;
    struct in_addr a4;
    if (InetPtonA(AF_INET, s, &a4) == 1) return TRUE;
    struct in6_addr a6;
    if (InetPtonA(AF_INET6, s, &a6) == 1) return TRUE;
    return FALSE;
}

BOOL NH_LoadConfig(const char* iniPath)
{
    if (!iniPath || !iniPath[0]) return FALSE;
    char buf[512];

    if (GetPrivateProfileStringA("NetHook", "Enabled", "", buf, sizeof(buf), iniPath) > 0)
        cfg_enabled = (atoi(buf) != 0) || (strcmp(buf, "true") == 0) || (strcmp(buf, "TRUE") == 0);
    if (GetPrivateProfileStringA("NetHook", "LogDebug", "", buf, sizeof(buf), iniPath) > 0)
        cfg_log_debug = (atoi(buf) != 0);
    if (GetPrivateProfileStringA("NetHook", "RemoteDns", "", buf, sizeof(buf), iniPath) > 0)
        cfg_remote_dns = (atoi(buf) != 0);
    if (GetPrivateProfileStringA("NetHook", "Udp", "", buf, sizeof(buf), iniPath) > 0)
        cfg_udp = (atoi(buf) != 0);

    if (GetPrivateProfileStringA("NetHook", "ProxyType", "", buf, sizeof(buf), iniPath) > 0)
    {
        if (strcmp(buf, "https") == 0 || strcmp(buf, "HTTPS") == 0 || strcmp(buf, "2") == 0)
        {
            cfg_proxy_type = 1;
            cfg_proxy_tls = TRUE;
        }
        else
        {
            cfg_proxy_type = (strcmp(buf, "http") == 0 || strcmp(buf, "HTTP") == 0 || strcmp(buf, "1") == 0) ? 1 : 0;
        }
    }
    if (GetPrivateProfileStringA("NetHook", "ProxyTls", "", buf, sizeof(buf), iniPath) > 0)
        cfg_proxy_tls = (atoi(buf) != 0) || (strcmp(buf, "true") == 0) || (strcmp(buf, "TRUE") == 0);
    if (GetPrivateProfileStringA("NetHook", "FallbackDirect", "", buf, sizeof(buf), iniPath) > 0)
        cfg_fallback_direct = (atoi(buf) != 0) || (strcmp(buf, "true") == 0) || (strcmp(buf, "TRUE") == 0);
    if (GetPrivateProfileStringA("NetHook", "NoProxy", "", buf, sizeof(buf), iniPath) > 0)
        ParseNoProxy(buf);
    if (GetPrivateProfileStringA("NetHook", "LogFallback", "", buf, sizeof(buf), iniPath) > 0)
        cfg_log_fallback = (atoi(buf) != 0) || (strcmp(buf, "true") == 0) || (strcmp(buf, "TRUE") == 0);
    if (GetPrivateProfileStringA("NetHook", "BypassLocal", "", buf, sizeof(buf), iniPath) > 0)
        cfg_bypass_local = (atoi(buf) != 0) || (strcmp(buf, "true") == 0) || (strcmp(buf, "TRUE") == 0);
    if (GetPrivateProfileStringA("NetHook", "ProxyTlsInsecure", "", buf, sizeof(buf), iniPath) > 0)
        cfg_proxy_tls_insecure = (atoi(buf) != 0) || (strcmp(buf, "true") == 0) || (strcmp(buf, "TRUE") == 0);

    if (GetPrivateProfileStringA("NetHook", "ProxyHost", "127.0.0.1", buf, sizeof(buf), iniPath) > 0)
        lstrcpynA(cfg_proxy_host, buf, sizeof(cfg_proxy_host));
    int port = GetPrivateProfileIntA("NetHook", "ProxyPort", 1080, iniPath);
    if (port > 0 && port < 65536) cfg_proxy_port = port;

    if (GetPrivateProfileStringA("NetHook", "ProxyUser", "", buf, sizeof(buf), iniPath) > 0)
        lstrcpynA(cfg_proxy_user, buf, sizeof(cfg_proxy_user));
    if (GetPrivateProfileStringA("NetHook", "ProxyPass", "", buf, sizeof(buf), iniPath) > 0)
        lstrcpynA(cfg_proxy_pass, buf, sizeof(cfg_proxy_pass));
    if (GetPrivateProfileStringA("NetHook", "Log", "", buf, sizeof(buf), iniPath) > 0)
        cfg_log_enabled = (atoi(buf) != 0) || (strcmp(buf, "true") == 0) || (strcmp(buf, "TRUE") == 0);
    if (GetPrivateProfileStringA("NetHook", "LogPath", "NetHook.log", buf, sizeof(buf), iniPath) > 0)
        lstrcpynA(cfg_log_path, buf, sizeof(cfg_log_path));

    NH_Log("Config loaded: enabled=%d remoteDns=%d udp=%d type=%s host=%s:%d",
        cfg_enabled, cfg_remote_dns, cfg_udp,
        cfg_proxy_type == 1 ? "HTTP" : "SOCKS5", cfg_proxy_host, cfg_proxy_port);
    return TRUE;
}

DWORD NH_ResolveHostToFake(const char* host)
{
    (void)host;
    return 0;
}

BOOL NH_IsIpLiteralStr(const char* s)
{
    return IsIpLiteral(s);
}

typedef struct
{
    DWORD net;
    DWORD mask;
} NoProxyRange;

static NoProxyRange g_noProxy[64];
static volatile LONG g_noProxyCount = 0;

void ParseNoProxy(const char* list)
{
    int count = 0;
    if (list && list[0])
    {
        char buf[512];
        lstrcpynA(buf, list, sizeof(buf));

        char* ctx = NULL;
        char* tok = strtok_s(buf, ",; ", &ctx);
        while (tok && count < (int)(sizeof(g_noProxy) / sizeof(g_noProxy[0])))
        {
            char* item = tok;
            int prefix = 32;
            char* slash = strchr(item, '/');
            if (slash)
            {
                *slash = 0;
                prefix = atoi(slash + 1);
            }
            if (prefix < 0) prefix = 0;
            if (prefix > 32) prefix = 32;

            struct in_addr a;
            if (InetPtonA(AF_INET, item, &a) == 1)
            {
                DWORD mask = (prefix == 0) ? 0 : (0xFFFFFFFFu << (32 - prefix));
                g_noProxy[count].net = ntohl(a.s_addr) & mask;
                g_noProxy[count].mask = mask;
                count++;
            }
            tok = strtok_s(NULL, ",; ", &ctx);
        }
    }
    InterlockedExchange(&g_noProxyCount, count);
    if (count > 0) NH_Log("NoProxy: %d range(s)", count);
}

BOOL NH_IsNoProxy(const struct sockaddr* sa)
{
    if (!sa || sa->sa_family != AF_INET) return FALSE;
    int count = (int)g_noProxyCount;
    if (count <= 0) return FALSE;

    DWORD ip = ntohl(((const struct sockaddr_in*)sa)->sin_addr.s_addr);
    for (int i = 0; i < count; i++)
        if ((ip & g_noProxy[i].mask) == g_noProxy[i].net) return TRUE;
    return FALSE;
}

BOOL NH_IsLocalAddress(const struct sockaddr* sa)
{
    if (!sa) return TRUE;

    if (sa->sa_family == AF_INET)
    {
        const struct sockaddr_in* si = (const struct sockaddr_in*)sa;
        DWORD a = ntohl(si->sin_addr.s_addr);
        if ((a >> 24) == 127) return TRUE;          // 127.0.0.0/8
        if ((a >> 24) == 0) return TRUE;            // 0.0.0.0/8
        return FALSE;
    }

    if (sa->sa_family == AF_INET6)
    {
        const struct sockaddr_in6* si6 = (const struct sockaddr_in6*)sa;
        const BYTE* b = (const BYTE*)&si6->sin6_addr;
        static const BYTE loopback[16] = { 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1 };
        if (memcmp(b, loopback, 16) == 0) return TRUE;   // ::1
        static const BYTE mapped[12] = { 0,0,0,0,0,0,0,0,0,0,0xFF,0xFF };
        if (memcmp(b, mapped, 12) == 0)
        {
            struct sockaddr_in v4;
            memset(&v4, 0, sizeof(v4));
            v4.sin_family = AF_INET;
            memcpy(&v4.sin_addr, b + 12, 4);
            return NH_IsLocalAddress((const struct sockaddr*)&v4);
        }
        return FALSE;
    }

    return TRUE;
}














