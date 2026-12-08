#include "NetHook.h"

typedef int (WSAAPI *FnGetpeername)(SOCKET, struct sockaddr*, int*);
typedef int (WSAAPI *FnGetsockname)(SOCKET, struct sockaddr*, int*);

FnGetpeername Real_getpeername = NULL;
static FnGetsockname Real_getsockname = NULL;

enum { SK_TCP = 1, SK_UDP = 2 };

struct SockEntry
{
    SOCKET s;
    SOCKET ps;
    SOCKET ctrl;
    int kind;
    struct sockaddr_storage target;
    int targetLen;
    struct sockaddr_storage relay;
    int relayLen;
    TlsConn* tls;
    WSAEVENT appEv;
    long appMask;
    BOOL poller;
    HWND asyncHwnd;
    u_int asyncMsg;
    BOOL asyncOn;
    BOOL used;
};

static struct SockEntry g_tab[NH_MAX_SOCKS];
static CRITICAL_SECTION g_cs;
static BOOL g_csReady = FALSE;

struct PendingEv
{
    SOCKET s;
    WSAEVENT ev;
    long evMask;
    BOOL evSet;
    HWND hwnd;
    u_int msg;
    long amask;
    BOOL asyncSet;
    BOOL used;
};

static struct PendingEv g_pend[NH_MAX_SOCKS];

void NH_TableInit(void)
{
    if (g_csReady) return;
    InitializeCriticalSection(&g_cs);
    memset(g_tab, 0, sizeof(g_tab));
    g_csReady = TRUE;
}

void NH_TableShutdown(void)
{
    if (g_csReady)
    {
        DeleteCriticalSection(&g_cs);
        g_csReady = FALSE;
    }
}

static struct SockEntry* TabFindLocked(SOCKET s)
{
    for (int i = 0; i < NH_MAX_SOCKS; i++)
        if (g_tab[i].used && g_tab[i].s == s) return &g_tab[i];
    return NULL;
}

static struct SockEntry* TabFindAnyLocked(SOCKET any)
{
    for (int i = 0; i < NH_MAX_SOCKS; i++)
    {
        if (!g_tab[i].used) continue;
        if (g_tab[i].s == any || g_tab[i].ps == any) return &g_tab[i];
    }
    return NULL;
}

static SOCKET TabLookupPs(SOCKET s)
{
    if (!g_csReady) return INVALID_SOCKET;
    SOCKET r = INVALID_SOCKET;
    EnterCriticalSection(&g_cs);
    struct SockEntry* e = TabFindLocked(s);
    if (e) r = e->ps;
    LeaveCriticalSection(&g_cs);
    return r;
}

static BOOL TabLookupEx(SOCKET s, SOCKET* ps, TlsConn** tls, int* kind)
{
    if (!g_csReady) return FALSE;
    BOOL r = FALSE;
    EnterCriticalSection(&g_cs);
    struct SockEntry* e = TabFindLocked(s);
    if (e)
    {
        if (ps) *ps = e->ps;
        if (tls) *tls = e->tls;
        if (kind) *kind = e->kind;
        r = TRUE;
    }
    LeaveCriticalSection(&g_cs);
    return r;
}

static void TabSetTls(SOCKET s, TlsConn* t)
{
    if (!g_csReady) return;
    EnterCriticalSection(&g_cs);
    struct SockEntry* e = TabFindLocked(s);
    if (e) e->tls = t;
    LeaveCriticalSection(&g_cs);
}

static BOOL TabHasBuffered(SOCKET s)
{
    if (!g_csReady) return FALSE;
    BOOL r = FALSE;
    EnterCriticalSection(&g_cs);
    struct SockEntry* e = TabFindLocked(s);
    if (e && e->tls && NH_TlsHasData(e->tls)) r = TRUE;
    LeaveCriticalSection(&g_cs);
    return r;
}

static BOOL TabKind(SOCKET s, int* kind)
{
    if (!g_csReady) return FALSE;
    BOOL r = FALSE;
    EnterCriticalSection(&g_cs);
    struct SockEntry* e = TabFindLocked(s);
    if (e) { if (kind) *kind = e->kind; r = TRUE; }
    LeaveCriticalSection(&g_cs);
    return r;
}

static BOOL TabGetPeer(SOCKET s, struct sockaddr_storage* out, int* outLen)
{
    if (!g_csReady) return FALSE;
    BOOL r = FALSE;
    EnterCriticalSection(&g_cs);
    struct SockEntry* e = TabFindLocked(s);
    if (e && e->targetLen > 0)
    {
        memcpy(out, &e->target, sizeof(*out));
        if (outLen) *outLen = e->targetLen;
        r = TRUE;
    }
    LeaveCriticalSection(&g_cs);
    return r;
}

static BOOL TabAdd(SOCKET s, SOCKET ps, int kind, const struct sockaddr* target, int targetLen,
    const struct sockaddr_storage* relay, int relayLen, SOCKET ctrl)
{
    if (!g_csReady) return FALSE;
    EnterCriticalSection(&g_cs);
    struct SockEntry* e = TabFindLocked(s);
    if (e)
    {
        e->ps = ps;
        e->ctrl = ctrl;
        e->kind = kind;
        if (target && targetLen > 0 && targetLen <= (int)sizeof(e->target))
        {
            memset(&e->target, 0, sizeof(e->target));
            memcpy(&e->target, target, targetLen);
            e->targetLen = targetLen;
        }
        if (relay && relayLen > 0)
        {
            memcpy(&e->relay, relay, sizeof(e->relay));
            e->relayLen = relayLen;
        }
        LeaveCriticalSection(&g_cs);
        return TRUE;
    }
    for (int i = 0; i < NH_MAX_SOCKS; i++)
    {
        if (!g_tab[i].used)
        {
            memset(&g_tab[i], 0, sizeof(g_tab[i]));
            g_tab[i].used = TRUE;
            g_tab[i].s = s;
            g_tab[i].ps = ps;
            g_tab[i].ctrl = ctrl;
            g_tab[i].kind = kind;
            if (target && targetLen > 0 && targetLen <= (int)sizeof(g_tab[i].target))
            {
                memcpy(&g_tab[i].target, target, targetLen);
                g_tab[i].targetLen = targetLen;
            }
            if (relay && relayLen > 0)
            {
                memcpy(&g_tab[i].relay, relay, sizeof(g_tab[i].relay));
                g_tab[i].relayLen = relayLen;
            }
            LeaveCriticalSection(&g_cs);
            return TRUE;
        }
    }
    LeaveCriticalSection(&g_cs);
    return FALSE;
}

static BOOL TabRemove(SOCKET s, SOCKET* ps, SOCKET* ctrl)
{
    if (!g_csReady) return FALSE;
    BOOL r = FALSE;
    EnterCriticalSection(&g_cs);
    struct SockEntry* e = TabFindLocked(s);
    if (e)
    {
        if (ps) *ps = e->ps;
        if (ctrl) *ctrl = e->ctrl;
        e->used = FALSE;
        r = TRUE;
    }
    LeaveCriticalSection(&g_cs);
    return r;
}

static void TabSetEvent(SOCKET s, WSAEVENT ev, long mask)
{
    if (!g_csReady) return;
    EnterCriticalSection(&g_cs);
    struct SockEntry* e = TabFindLocked(s);
    if (e) { e->appEv = ev; e->appMask = mask; }
    else
    {
        struct PendingEv* p = NULL;
        for (int i = 0; i < NH_MAX_SOCKS; i++)
            if (g_pend[i].used && g_pend[i].s == s) { p = &g_pend[i]; break; }
        if (!p)
        {
            for (int i = 0; i < NH_MAX_SOCKS; i++)
                if (!g_pend[i].used) { p = &g_pend[i]; break; }
        }
        if (p)
        {
            memset(p, 0, sizeof(*p));
            p->used = TRUE;
            p->s = s;
            p->ev = ev;
            p->evMask = mask;
            p->evSet = TRUE;
        }
    }
    LeaveCriticalSection(&g_cs);
}

static void TabSetAsync(SOCKET s, HWND h, u_int msg, long mask)
{
    if (!g_csReady) return;
    EnterCriticalSection(&g_cs);
    struct SockEntry* e = TabFindLocked(s);
    if (e) { e->asyncHwnd = h; e->asyncMsg = msg; e->asyncOn = TRUE; }
    else
    {
        struct PendingEv* p = NULL;
        for (int i = 0; i < NH_MAX_SOCKS; i++)
            if (g_pend[i].used && g_pend[i].s == s) { p = &g_pend[i]; break; }
        if (!p)
        {
            for (int i = 0; i < NH_MAX_SOCKS; i++)
                if (!g_pend[i].used) { p = &g_pend[i]; break; }
        }
        if (p)
        {
            p->used = TRUE;
            p->s = s;
            p->hwnd = h;
            p->msg = msg;
            p->amask = mask;
            p->asyncSet = TRUE;
        }
    }
    LeaveCriticalSection(&g_cs);
}

static DWORD WINAPI PollerProc(LPVOID param)
{
    SOCKET s = (SOCKET)(ULONG_PTR)param;
    for (;;)
    {
        SOCKET ps = INVALID_SOCKET;
        WSAEVENT ev = NULL;
        long mask = 0;
        HWND h = NULL;
        u_int msg = 0;
        BOOL async = FALSE;
        BOOL alive = FALSE;

        EnterCriticalSection(&g_cs);
        struct SockEntry* e = TabFindLocked(s);
        if (e)
        {
            ps = e->ps;
            ev = e->appEv;
            mask = e->appMask;
            h = e->asyncHwnd;
            msg = e->asyncMsg;
            async = e->asyncOn;
            alive = TRUE;
        }
        LeaveCriticalSection(&g_cs);

        if (!alive || ps == INVALID_SOCKET) break;
        if (!ev && !async) break;

        if (TabHasBuffered(s))
        {
            if (ev) SetEvent(ev);
            if (async && h) PostMessageA(h, msg, (WPARAM)s, (LPARAM)FD_READ);
            Sleep(50);
            continue;
        }

        fd_set rd, wr, ex;
        FD_ZERO(&rd); FD_ZERO(&wr); FD_ZERO(&ex);
        int want = 0;
        if (mask & FD_READ) { FD_SET(ps, &rd); want = 1; }
        if (mask & FD_WRITE) { FD_SET(ps, &wr); want = 1; }
        if (mask & FD_CLOSE) { FD_SET(ps, &ex); want = 1; }
        if (!want)
        {
            if (async) { FD_SET(ps, &rd); FD_SET(ps, &ex); }
            else break;
        }

        struct timeval tv;
        tv.tv_sec = 0;
        tv.tv_usec = 100000;

        int rc = Real_select(0, &rd, &wr, &ex, &tv);
        if (rc == SOCKET_ERROR) break;

        if (rc > 0)
        {
            long events = 0;
            if (rd.fd_count) events |= FD_READ;
            if (wr.fd_count) events |= FD_WRITE;
            if (ex.fd_count) events |= FD_CLOSE;
            if (events)
            {
                if (ev) SetEvent(ev);
                if (async && h) PostMessageA(h, msg, (WPARAM)s, (LPARAM)events);
            }
        }
    }
    return 0;
}

static void TabApplyPending(SOCKET s)
{
    if (!g_csReady) return;
    WSAEVENT ev = NULL;
    long evMask = 0;
    BOOL evSet = FALSE;
    HWND h = NULL;
    u_int msg = 0;
    BOOL asyncSet = FALSE;
    BOOL needPoller = FALSE;

    EnterCriticalSection(&g_cs);
    struct SockEntry* e = TabFindLocked(s);
    if (e)
    {
        if (e->appEv) { ev = e->appEv; evMask = e->appMask; evSet = TRUE; }
        if (e->asyncOn) { h = e->asyncHwnd; msg = e->asyncMsg; asyncSet = TRUE; }
    }
    for (int i = 0; i < NH_MAX_SOCKS; i++)
    {
        if (g_pend[i].used && g_pend[i].s == s)
        {
            if (g_pend[i].evSet) { ev = g_pend[i].ev; evMask = g_pend[i].evMask; evSet = TRUE; }
            if (g_pend[i].asyncSet) { h = g_pend[i].hwnd; msg = g_pend[i].msg; asyncSet = TRUE; }
            g_pend[i].used = FALSE;
            break;
        }
    }
    if (e)
    {
        e->appEv = ev;
        e->appMask = evMask;
        e->asyncHwnd = h;
        e->asyncMsg = msg;
        e->asyncOn = asyncSet;
        if ((evSet || asyncSet) && !e->poller)
        {
            e->poller = TRUE;
            needPoller = TRUE;
        }
    }
    LeaveCriticalSection(&g_cs);

    if (needPoller)
    {
        HANDLE t = CreateThread(NULL, 0, PollerProc, (LPVOID)(ULONG_PTR)s, 0, NULL);
        if (t) CloseHandle(t);
    }
    if (evSet || asyncSet)
        NH_Debug("events applied for %llu (ev=%d async=%d)", (unsigned long long)s, evSet, asyncSet);
}

static BOOL IsNonBlocking(SOCKET s, u_long* out)
{
    u_long nb = 0;
    if (Real_ioctlsocket && Real_ioctlsocket(s, FIONBIO, &nb) == 0)
    {
        if (out) *out = nb;
        return nb != 0;
    }
    return FALSE;
}

static void CopyOptions(SOCKET from, SOCKET to)
{
    int v = 0;
    int len = sizeof(v);
    if (Real_getsockopt(from, IPPROTO_TCP, TCP_NODELAY, (char*)&v, &len) == 0)
        Real_setsockopt(to, IPPROTO_TCP, TCP_NODELAY, (const char*)&v, sizeof(v));

    len = sizeof(v);
    if (Real_getsockopt(from, SOL_SOCKET, SO_RCVTIMEO, (char*)&v, &len) == 0 && v > 0)
        Real_setsockopt(to, SOL_SOCKET, SO_RCVTIMEO, (const char*)&v, sizeof(v));

    len = sizeof(v);
    if (Real_getsockopt(from, SOL_SOCKET, SO_SNDTIMEO, (char*)&v, &len) == 0 && v > 0)
        Real_setsockopt(to, SOL_SOCKET, SO_SNDTIMEO, (const char*)&v, sizeof(v));
}

static int ConnectProxied(SOCKET s, const struct sockaddr* name, int namelen, BOOL viaWsa)
{
    (void)namelen;
    (void)viaWsa;

    if (!cfg_enabled || !name) return -1;
    if (name->sa_family != AF_INET && name->sa_family != AF_INET6) return -1;

    char addr[256];
    NH_SockAddrToString(name, addr, sizeof(addr));

    if (NH_IsNoProxy(name))
    {
        NH_Debug("noproxy %s (direct)", addr);
        return 1;
    }

    if (cfg_bypass_local && NH_IsLocalAddress(name))
    {
        NH_Debug("bypass local %s (direct)", addr);
        return 1;
    }

    char hostName[256];
    BOOL haveHost = FALSE;
    if (name->sa_family == AF_INET)
    {
        const struct sockaddr_in* si = (const struct sockaddr_in*)name;
        if (NH_FakeDnsLookup(si->sin_addr.s_addr, hostName, sizeof(hostName)))
            haveHost = TRUE;
    }

    int sockType = 0;
    int tl = sizeof(sockType);
    if (Real_getsockopt(s, SOL_SOCKET, SO_TYPE, (char*)&sockType, &tl) != 0)
        sockType = SOCK_STREAM;

    if (sockType == SOCK_DGRAM)
    {
        struct sockaddr_storage relay;
        int relayLen = 0;
        SOCKET ctrl = INVALID_SOCKET;
        SOCKET u = NH_UdpAssociate(haveHost ? hostName : NULL, name, &relay, &relayLen, &ctrl);
        if (u == INVALID_SOCKET)
        {
            NH_Fallback("UDP associate failed for %s", addr);
            return -1;
        }
        if (!TabAdd(s, u, SK_UDP, name, sizeof(struct sockaddr_in), &relay, relayLen, ctrl))
        {
            Real_closesocket(u);
            Real_closesocket(ctrl);
            return -1;
        }
        NH_Debug("udp associate ok for %s", addr);
        return 0;
    }

    u_long nb = 0;
    BOOL wasNonBlocking = IsNonBlocking(s, &nb);
    if (wasNonBlocking)
    {
        u_long zero = 0;
        Real_ioctlsocket(s, FIONBIO, &zero);
    }

    TlsConn* tls = NULL;
    SOCKET ps = NH_ConnectViaProxy2(name, haveHost ? hostName : NULL, &tls);
    if (ps == INVALID_SOCKET)
    {
        if (wasNonBlocking)
        {
            u_long one = 1;
            Real_ioctlsocket(s, FIONBIO, &one);
        }
        NH_Fallback("Proxy connect failed for %s (%s)", addr, cfg_fallback_direct ? "fallback direct" : "blocked");
        return -1;
    }

    CopyOptions(s, ps);
    if (wasNonBlocking)
    {
        u_long one = 1;
        Real_ioctlsocket(ps, FIONBIO, &one);
        Real_ioctlsocket(s, FIONBIO, &one);
    }

    if (!TabAdd(s, ps, SK_TCP, name, (name->sa_family == AF_INET) ? sizeof(struct sockaddr_in) : sizeof(struct sockaddr_in6), NULL, 0, INVALID_SOCKET))
    {
        Real_closesocket(ps);
        return -1;
    }

    if (tls) TabSetTls(s, tls);
    TabApplyPending(s);
    NH_Debug("connect(%llu) %s proxied%s%s", (unsigned long long)s, addr,
        haveHost ? " host=" : "", haveHost ? hostName : "");
    WSASetLastError(0);
    return 0;
}

int WSAAPI Hook_connect(SOCKET s, const struct sockaddr* name, int namelen)
{
    if (!cfg_enabled || !name) return Real_connect(s, name, namelen);

    int r = ConnectProxied(s, name, namelen, FALSE);
    if (r == 0) return 0;
    if (r == 1) return Real_connect(s, name, namelen);

    if (!cfg_fallback_direct)
    {
        char a[256];
        NH_SockAddrToString(name, a, sizeof(a));
        NH_Fallback("Proxy unavailable for %s, blocked (FallbackDirect=false)", a);
        WSASetLastError(WSAECONNREFUSED);

        return SOCKET_ERROR;
    }
    return Real_connect(s, name, namelen);
}

int WSAAPI Hook_WSAConnect(SOCKET s, const struct sockaddr* name, int namelen,
    LPWSABUF lpCallerData, LPWSABUF lpCalleeData, LPQOS lpSQOS, LPQOS lpGQOS)
{
    if (!cfg_enabled || !name)
        return Real_WSAConnect(s, name, namelen, lpCallerData, lpCalleeData, lpSQOS, lpGQOS);

    int r = ConnectProxied(s, name, namelen, TRUE);
    if (r == 0) return 0;
    if (r == 1) return Real_WSAConnect(s, name, namelen, lpCallerData, lpCalleeData, lpSQOS, lpGQOS);

    if (!cfg_fallback_direct)
    {
        WSASetLastError(WSAECONNREFUSED);
        return SOCKET_ERROR;
    }
    return Real_WSAConnect(s, name, namelen, lpCallerData, lpCalleeData, lpSQOS, lpGQOS);
}

static int UdpSend(SOCKET s, const char* buf, int len, const struct sockaddr* to)
{
    if (!to || (to->sa_family != AF_INET && to->sa_family != AF_INET6)) return WSAEAFNOSUPPORT;

    struct sockaddr_storage relay;
    int relayLen = 0;
    SOCKET ps = INVALID_SOCKET;
    SOCKET ctrl = INVALID_SOCKET;

    EnterCriticalSection(&g_cs);
    struct SockEntry* e = TabFindLocked(s);
    if (e && e->kind == SK_UDP)
    {
        ps = e->ps;
        memcpy(&relay, &e->relay, sizeof(relay));
        relayLen = e->relayLen;
    }
    LeaveCriticalSection(&g_cs);

    if (ps == INVALID_SOCKET)
    {
        SOCKET c = INVALID_SOCKET;
        SOCKET u = NH_UdpAssociate(NULL, to, &relay, &relayLen, &c);
        if (u == INVALID_SOCKET) return WSAECONNREFUSED;
        if (!TabAdd(s, u, SK_UDP, to, (to->sa_family == AF_INET) ? sizeof(struct sockaddr_in) : sizeof(struct sockaddr_in6), &relay, relayLen, c))
        {
            Real_closesocket(u);
            Real_closesocket(c);
            return WSAECONNREFUSED;
        }
        ps = u;
    }

    char* pkt = (char*)malloc(len + 32);
    if (!pkt) return WSAENOBUFS;

    int hl = 0;
    pkt[hl++] = 0; pkt[hl++] = 0; pkt[hl++] = 0;

    char hostName[256];
    if (to->sa_family == AF_INET &&
        NH_FakeDnsLookup(((const struct sockaddr_in*)to)->sin_addr.s_addr, hostName, sizeof(hostName)))
    {
        size_t hlen = strlen(hostName);
        pkt[hl++] = 3;
        pkt[hl++] = (char)hlen;
        memcpy(pkt + hl, hostName, hlen); hl += (int)hlen;
        int port = ntohs(((const struct sockaddr_in*)to)->sin_port);
        pkt[hl++] = (char)((port >> 8) & 0xFF);
        pkt[hl++] = (char)(port & 0xFF);
    }
    else if (to->sa_family == AF_INET)
    {
        const struct sockaddr_in* si = (const struct sockaddr_in*)to;
        pkt[hl++] = 1;
        memcpy(pkt + hl, &si->sin_addr, 4); hl += 4;
        memcpy(pkt + hl, &si->sin_port, 2); hl += 2;
    }
    else
    {
        const struct sockaddr_in6* si6 = (const struct sockaddr_in6*)to;
        pkt[hl++] = 4;
        memcpy(pkt + hl, &si6->sin6_addr, 16); hl += 16;
        memcpy(pkt + hl, &si6->sin6_port, 2); hl += 2;
    }
    memcpy(pkt + hl, buf, len);

    int rc = Real_send(ps, pkt, hl + len, 0);
    int err = WSAGetLastError();
    free(pkt);
    if (rc == SOCKET_ERROR) return err;
    return len;
}

static int UdpRecv(SOCKET s, char* buf, int len, struct sockaddr* from, int* fromlen)
{
    SOCKET ps = TabLookupPs(s);
    if (ps == INVALID_SOCKET) return WSAENOTCONN;

    char* pkt = (char*)malloc(65536);
    if (!pkt) return WSAENOBUFS;

    int n = Real_recv(ps, pkt, 65536, 0);
    if (n <= 0)
    {
        int err = WSAGetLastError();
        free(pkt);
        return err ? err : WSAECONNRESET;
    }

    int hl = 0;
    if (n < 4) { free(pkt); return WSAECONNRESET; }
    hl = 3;
    int atyp = (unsigned char)pkt[hl++];
    struct sockaddr_storage src;
    memset(&src, 0, sizeof(src));
    int srcLen = 0;

    if (atyp == 1)
    {
        struct sockaddr_in* si = (struct sockaddr_in*)&src;
        si->sin_family = AF_INET;
        memcpy(&si->sin_addr, pkt + hl, 4); hl += 4;
        memcpy(&si->sin_port, pkt + hl, 2); hl += 2;
        srcLen = sizeof(struct sockaddr_in);
    }
    else if (atyp == 4)
    {
        struct sockaddr_in6* si6 = (struct sockaddr_in6*)&src;
        si6->sin6_family = AF_INET6;
        memcpy(&si6->sin6_addr, pkt + hl, 16); hl += 16;
        memcpy(&si6->sin6_port, pkt + hl, 2); hl += 2;
        srcLen = sizeof(struct sockaddr_in6);
    }
    else if (atyp == 3)
    {
        int nl = (unsigned char)pkt[hl++];
        hl += nl;
        hl += 2;
        struct sockaddr_in* si = (struct sockaddr_in*)&src;
        si->sin_family = AF_INET;
        si->sin_port = 0;
        srcLen = sizeof(struct sockaddr_in);
    }
    else
    {
        free(pkt);
        return WSAECONNRESET;
    }

    if (hl > n) { free(pkt); return WSAECONNRESET; }

    int payload = n - hl;
    if (payload > len) payload = len;
    memcpy(buf, pkt + hl, payload);
    free(pkt);

    if (from && fromlen && *fromlen >= srcLen && srcLen > 0)
    {
        memcpy(from, &src, srcLen);
        *fromlen = srcLen;
    }
    return payload;
}

int WSAAPI Hook_send(SOCKET s, const char* buf, int len, int flags)
{
    SOCKET ps = INVALID_SOCKET;
    TlsConn* tls = NULL;
    int kind = 0;
    if (TabLookupEx(s, &ps, &tls, &kind) && kind == SK_TCP)
    {
        if (tls)
        {
            int rc = NH_TlsSend(tls, buf, len);
            return rc;
        }
        return Real_send(ps, buf, len, flags);
    }
    return Real_send(s, buf, len, flags);
}

int WSAAPI Hook_recv(SOCKET s, char* buf, int len, int flags)
{
    int kind = 0;
    if (TabKind(s, &kind) && kind == SK_UDP)
    {
        int rc = UdpRecv(s, buf, len, NULL, NULL);
        if (rc > 0) return rc;
        WSASetLastError(rc);
        return SOCKET_ERROR;
    }
    SOCKET ps = INVALID_SOCKET;
    TlsConn* tls = NULL;
    if (TabLookupEx(s, &ps, &tls, &kind) && kind == SK_TCP)
    {
        int rc;
        if (tls)
        {
            rc = NH_TlsRecv(tls, buf, len);
            int err = WSAGetLastError();
            static volatile LONG dbg = 0;
            if (InterlockedIncrement(&dbg) <= 12)
                NH_Debug("recv(tls) %llu rc=%d err=%d", (unsigned long long)s, rc, err);
            WSASetLastError(err);
            return rc;
        }
        rc = Real_recv(ps, buf, len, flags);
        int err = WSAGetLastError();
        static volatile LONG dbg2 = 0;
        if (InterlockedIncrement(&dbg2) <= 12)
        {
            u_long avail = 0;
            Real_ioctlsocket(ps, FIONREAD, &avail);
            NH_Debug("recv %llu->%llu rc=%d err=%d avail=%lu", (unsigned long long)s, (unsigned long long)ps, rc, err, avail);
        }
        WSASetLastError(err);
        return rc;
    }
    return Real_recv(s, buf, len, flags);
}

int WSAAPI Hook_sendto(SOCKET s, const char* buf, int len, int flags,
    const struct sockaddr* to, int tolen)
{
    (void)flags; (void)tolen;
    if (cfg_enabled && cfg_udp && to && !NH_IsNoProxy(to) && !(cfg_bypass_local && NH_IsLocalAddress(to)))
    {
        int kind = 0;
        int st = SOCK_STREAM;
        int tl = sizeof(st);
        Real_getsockopt(s, SOL_SOCKET, SO_TYPE, (char*)&st, &tl);
        if (st == SOCK_DGRAM)
        {
            int rc = UdpSend(s, buf, len, to);
            if (rc >= 0) return rc;
            WSASetLastError(rc);
            return SOCKET_ERROR;
        }
        if (TabKind(s, &kind)) return Real_sendto(TabLookupPs(s), buf, len, flags, to, tolen);
    }
    return Real_sendto(s, buf, len, flags, to, tolen);
}

int WSAAPI Hook_recvfrom(SOCKET s, char* buf, int len, int flags,
    struct sockaddr* from, int* fromlen)
{
    (void)flags;
    int kind = 0;
    if (cfg_enabled && TabKind(s, &kind) && kind == SK_UDP)
    {
        int rc = UdpRecv(s, buf, len, from, fromlen);
        if (rc > 0) return rc;
        WSASetLastError(rc);
        return SOCKET_ERROR;
    }
    SOCKET ps = TabLookupPs(s);
    if (ps != INVALID_SOCKET) return Real_recvfrom(ps, buf, len, flags, from, fromlen);
    return Real_recvfrom(s, buf, len, flags, from, fromlen);
}

static void CompleteOv(LPWSAOVERLAPPED ov, DWORD err, DWORD bytes, DWORD flags,
    LPWSAOVERLAPPED_COMPLETION_ROUTINE cr);

int WSAAPI Hook_WSASend(SOCKET s, LPWSABUF bufs, DWORD cnt, LPDWORD sent,
    DWORD flags, LPWSAOVERLAPPED ov, LPWSAOVERLAPPED_COMPLETION_ROUTINE cr)
{
    SOCKET ps = INVALID_SOCKET;
    TlsConn* tls = NULL;
    int kind = 0;
    if (TabLookupEx(s, &ps, &tls, &kind) && kind == SK_TCP)
    {
        if (!tls)
            return Real_WSASend(ps, bufs, cnt, sent, flags, ov, cr);

        int total = 0;
        for (DWORD i = 0; i < cnt; i++) total += (int)bufs[i].len;
        char* tmp = (char*)malloc(total > 0 ? total : 1);
        if (!tmp) return WSAENOBUFS;
        int off = 0;
        for (DWORD i = 0; i < cnt; i++)
        {
            memcpy(tmp + off, bufs[i].buf, bufs[i].len);
            off += (int)bufs[i].len;
        }
        int rc = NH_TlsSend(tls, tmp, total);
        free(tmp);
        if (rc < 0)
        {
            DWORD err = (DWORD)WSAGetLastError();
            if (ov) { CompleteOv(ov, err, 0, 0, cr); return SOCKET_ERROR; }
            WSASetLastError((int)err);
            return SOCKET_ERROR;
        }
        if (sent) *sent = (DWORD)rc;
        if (ov) { CompleteOv(ov, 0, (DWORD)rc, 0, cr); return 0; }
        return 0;
    }
    return Real_WSASend(s, bufs, cnt, sent, flags, ov, cr);
}

int WSAAPI Hook_WSARecv(SOCKET s, LPWSABUF bufs, DWORD cnt, LPDWORD recvd,
    LPDWORD flags, LPWSAOVERLAPPED ov, LPWSAOVERLAPPED_COMPLETION_ROUTINE cr)
{
    SOCKET ps = INVALID_SOCKET;
    TlsConn* tls = NULL;
    int kind = 0;
    if (TabLookupEx(s, &ps, &tls, &kind) && kind == SK_TCP)
    {
        if (!tls)
            return Real_WSARecv(ps, bufs, cnt, recvd, flags, ov, cr);

        int total = 0;
        for (DWORD i = 0; i < cnt; i++) total += (int)bufs[i].len;
        char* tmp = (char*)malloc(total > 0 ? total : 1);
        if (!tmp) return WSAENOBUFS;
        int rc = NH_TlsRecv(tls, tmp, total);
        if (rc <= 0)
        {
            int err = WSAGetLastError();
            free(tmp);
            if (ov) { CompleteOv(ov, (DWORD)err, 0, 0, cr); return SOCKET_ERROR; }
            WSASetLastError(err);
            return SOCKET_ERROR;
        }
        int off = 0, left = rc;
        for (DWORD i = 0; i < cnt && left > 0; i++)
        {
            int n = (int)bufs[i].len;
            if (n > left) n = left;
            memcpy(bufs[i].buf, tmp + off, n);
            off += n;
            left -= n;
        }
        free(tmp);
        if (recvd) *recvd = (DWORD)rc;
        if (ov) { CompleteOv(ov, 0, (DWORD)rc, 0, cr); return 0; }
        return 0;
    }
    return Real_WSARecv(s, bufs, cnt, recvd, flags, ov, cr);
}

static void CompleteOv(LPWSAOVERLAPPED ov, DWORD err, DWORD bytes, DWORD flags,
    LPWSAOVERLAPPED_COMPLETION_ROUTINE cr)
{
    if (!ov) return;
    ov->Internal = err;
    ov->InternalHigh = bytes;
    if (ov->hEvent) SetEvent(ov->hEvent);
    if (cr) cr(err, bytes, ov, flags);
}

int WSAAPI Hook_WSASendTo(SOCKET s, LPWSABUF bufs, DWORD cnt, LPDWORD sent,
    DWORD flags, const struct sockaddr* to, int tolen,
    LPWSAOVERLAPPED ov, LPWSAOVERLAPPED_COMPLETION_ROUTINE cr)
{
    int kind = 0;
    if (cfg_enabled && cfg_udp && to && TabKind(s, &kind) && kind == SK_UDP)
    {
        int total = 0;
        for (DWORD i = 0; i < cnt; i++) total += (int)bufs[i].len;
        char* tmp = (char*)malloc(total > 0 ? total : 1);
        if (!tmp) return WSAENOBUFS;
        int off = 0;
        for (DWORD i = 0; i < cnt; i++)
        {
            memcpy(tmp + off, bufs[i].buf, bufs[i].len);
            off += (int)bufs[i].len;
        }
        int rc = UdpSend(s, tmp, total, to);
        free(tmp);
        if (rc < 0)
        {
            DWORD err = (DWORD)rc;
            if (ov) { CompleteOv(ov, err, 0, 0, cr); return SOCKET_ERROR; }
            WSASetLastError((int)err);
            return SOCKET_ERROR;
        }
        if (sent) *sent = (DWORD)rc;
        if (ov) { CompleteOv(ov, 0, (DWORD)rc, 0, cr); return 0; }
        return 0;
    }
    SOCKET ps = TabLookupPs(s);
    if (ps != INVALID_SOCKET)
        return Real_WSASendTo(ps, bufs, cnt, sent, flags, to, tolen, ov, cr);
    return Real_WSASendTo(s, bufs, cnt, sent, flags, to, tolen, ov, cr);
}

int WSAAPI Hook_WSARecvFrom(SOCKET s, LPWSABUF bufs, DWORD cnt, LPDWORD recvd,
    LPDWORD flags, struct sockaddr* from, LPINT fromlen,
    LPWSAOVERLAPPED ov, LPWSAOVERLAPPED_COMPLETION_ROUTINE cr)
{
    int kind = 0;
    if (cfg_enabled && cfg_udp && TabKind(s, &kind) && kind == SK_UDP)
    {
        int total = 0;
        for (DWORD i = 0; i < cnt; i++) total += (int)bufs[i].len;
        char* tmp = (char*)malloc(total > 0 ? total : 1);
        if (!tmp) return WSAENOBUFS;
        int fl = fromlen ? *fromlen : 0;
        int rc = UdpRecv(s, tmp, total, from, fromlen);
        if (rc <= 0)
        {
            free(tmp);
            if (ov) { CompleteOv(ov, (DWORD)rc, 0, 0, cr); return SOCKET_ERROR; }
            WSASetLastError(rc);
            return SOCKET_ERROR;
        }
        int off = 0;
        int left = rc;
        for (DWORD i = 0; i < cnt && left > 0; i++)
        {
            int n = (int)bufs[i].len;
            if (n > left) n = left;
            memcpy(bufs[i].buf, tmp + off, n);
            bufs[i].len = (ULONG)n;
            off += n;
            left -= n;
        }
        free(tmp);
        (void)fl;
        if (recvd) *recvd = (DWORD)rc;
        if (ov) { CompleteOv(ov, 0, (DWORD)rc, 0, cr); return 0; }
        return 0;
    }
    SOCKET ps = TabLookupPs(s);
    if (ps != INVALID_SOCKET)
        return Real_WSARecvFrom(ps, bufs, cnt, recvd, flags, from, fromlen, ov, cr);
    return Real_WSARecvFrom(s, bufs, cnt, recvd, flags, from, fromlen, ov, cr);
}

BOOL WSAAPI Hook_WSAGetOverlappedResult(SOCKET s, LPWSAOVERLAPPED ov,
    LPDWORD transferred, BOOL wait, LPDWORD flags)
{
    SOCKET ps = TabLookupPs(s);
    if (ps != INVALID_SOCKET)
        return Real_WSAGetOverlappedResult(ps, ov, transferred, wait, flags);
    return Real_WSAGetOverlappedResult(s, ov, transferred, wait, flags);
}

int WSAAPI Hook_closesocket(SOCKET s)
{
    SOCKET ps = INVALID_SOCKET;
    SOCKET ctrl = INVALID_SOCKET;
    TlsConn* tls = NULL;
    if (cfg_enabled)
    {
        EnterCriticalSection(&g_cs);
        struct SockEntry* e = TabFindLocked(s);
        if (e) tls = e->tls;
        LeaveCriticalSection(&g_cs);
        if (TabRemove(s, &ps, &ctrl))
        {
            if (tls) NH_TlsFree(tls);
            if (ps != INVALID_SOCKET) Real_closesocket(ps);
            if (ctrl != INVALID_SOCKET) Real_closesocket(ctrl);
        }
    }
    return Real_closesocket(s);
}

int WSAAPI Hook_shutdown(SOCKET s, int how)
{
    SOCKET ps = TabLookupPs(s);
    if (ps != INVALID_SOCKET) return Real_shutdown(ps, how);
    return Real_shutdown(s, how);
}

int WSAAPI Hook_select(int nfds, fd_set* rd, fd_set* wr, fd_set* ex, const struct timeval* tv)
{
    (void)nfds;
    if (!cfg_enabled || (!rd && !wr && !ex))
        return Real_select(nfds, rd, wr, ex, tv);

    fd_set rdc, wrc, exc;
    fd_set* prd = NULL; fd_set* pwr = NULL; fd_set* pex = NULL;

    if (rd) { rdc = *rd; prd = &rdc; }
    if (wr) { wrc = *wr; pwr = &wrc; }
    if (ex) { exc = *ex; pex = &exc; }

    for (int pass = 0; pass < 3; pass++)
    {
        fd_set* f = pass == 0 ? prd : pass == 1 ? pwr : pex;
        if (!f) continue;
        for (u_int i = 0; i < f->fd_count; i++)
        {
            SOCKET ps = TabLookupPs(f->fd_array[i]);
            if (ps != INVALID_SOCKET) f->fd_array[i] = ps;
        }
    }

    SOCKET bufferedFds[FD_SETSIZE];
    int bufferedCount = 0;
    if (rd && cfg_enabled)
    {
        for (u_int i = 0; i < rd->fd_count && bufferedCount < FD_SETSIZE; i++)
            if (TabHasBuffered(rd->fd_array[i])) bufferedFds[bufferedCount++] = rd->fd_array[i];
    }

    struct timeval zero;
    zero.tv_sec = 0;
    zero.tv_usec = 0;
    const struct timeval* tvUse = bufferedCount ? &zero : tv;

    int rc = Real_select(nfds, prd, pwr, pex, tvUse);

    if (rc != SOCKET_ERROR)
    {
        for (int pass = 0; pass < 3; pass++)
        {
            fd_set* f = pass == 0 ? prd : pass == 1 ? pwr : pex;
            if (!f) continue;
            for (u_int i = 0; i < f->fd_count; i++)
            {
                EnterCriticalSection(&g_cs);
                struct SockEntry* e = TabFindAnyLocked(f->fd_array[i]);
                if (e && e->ps == f->fd_array[i]) f->fd_array[i] = e->s;
                LeaveCriticalSection(&g_cs);
            }
        }
        if (rd) *rd = rdc;
        if (wr) *wr = wrc;
        if (ex) *ex = exc;

        for (int i = 0; i < bufferedCount; i++)
        {
            if (!rd) break;
            if (!FD_ISSET(bufferedFds[i], rd))
            {
                FD_SET(bufferedFds[i], rd);
                rc++;
            }
        }
    }
    return rc;
}

static void FakeDnsApplyA(ADDRINFOA* res, const char* node)
{
    if (!res || !node) return;
    for (ADDRINFOA* p = res; p; p = p->ai_next)
    {
        if (p->ai_family != AF_INET || !p->ai_addr) continue;
        struct sockaddr_in* si = (struct sockaddr_in*)p->ai_addr;
        DWORD fake = NH_FakeDnsNextIp();
        si->sin_addr.s_addr = fake;
        NH_FakeDnsAdd(node, fake);
    }
}

int WSAAPI Hook_getaddrinfo(PCSTR node, PCSTR service, const ADDRINFOA* hints, PADDRINFOA* result)
{
    int rc = Real_getaddrinfo(node, service, hints, result);
    if (rc != 0 || !result || !*result) return rc;
    if (!cfg_enabled || !cfg_remote_dns) return rc;
    if (!node || !node[0] || NH_IsIpLiteralStr(node)) return rc;
    FakeDnsApplyA(*result, node);
    NH_Debug("dns fake: %s", node);
    return rc;
}

int WSAAPI Hook_GetAddrInfoW(PCWSTR node, PCWSTR service, const ADDRINFOW* hints, PADDRINFOW* result)
{
    int rc = Real_GetAddrInfoW(node, service, hints, result);
    if (rc != 0 || !result || !*result) return rc;
    if (!cfg_enabled || !cfg_remote_dns) return rc;
    if (!node || !node[0]) return rc;

    char host[256] = "";
    WideCharToMultiByte(CP_ACP, 0, node, -1, host, sizeof(host), NULL, NULL);
    if (!host[0] || NH_IsIpLiteralStr(host)) return rc;

    for (ADDRINFOW* p = *result; p; p = p->ai_next)
    {
        if (p->ai_family != AF_INET || !p->ai_addr) continue;
        struct sockaddr_in* si = (struct sockaddr_in*)p->ai_addr;
        DWORD fake = NH_FakeDnsNextIp();
        si->sin_addr.s_addr = fake;
        NH_FakeDnsAdd(host, fake);
    }
    NH_Debug("dns fake (W): %s", host);
    return rc;
}

int WSAAPI Hook_setsockopt(SOCKET s, int level, int opt, const char* val, int len)
{
    SOCKET ps = TabLookupPs(s);
    if (ps != INVALID_SOCKET)
    {
        Real_setsockopt(ps, level, opt, val, len);
        if (level == SOL_SOCKET && (opt == SO_RCVTIMEO || opt == SO_SNDTIMEO))
            return 0;
    }
    return Real_setsockopt(s, level, opt, val, len);
}

int WSAAPI Hook_getsockopt(SOCKET s, int level, int opt, char* val, int* len)
{
    SOCKET ps = TabLookupPs(s);
    if (ps != INVALID_SOCKET)
        return Real_getsockopt(ps, level, opt, val, len);
    return Real_getsockopt(s, level, opt, val, len);
}

int WSAAPI Hook_ioctlsocket(SOCKET s, long cmd, u_long* argp)
{
    SOCKET ps = TabLookupPs(s);
    if (ps != INVALID_SOCKET)
        return Real_ioctlsocket(ps, cmd, argp);
    return Real_ioctlsocket(s, cmd, argp);
}

int WSAAPI Hook_WSAIoctl(SOCKET s, DWORD code, LPVOID in, DWORD inLen,
    LPVOID out, DWORD outLen, LPDWORD ret, LPWSAOVERLAPPED ov,
    LPWSAOVERLAPPED_COMPLETION_ROUTINE cr)
{
    SOCKET ps = TabLookupPs(s);
    if (ps != INVALID_SOCKET)
        return Real_WSAIoctl(ps, code, in, inLen, out, outLen, ret, ov, cr);
    return Real_WSAIoctl(s, code, in, inLen, out, outLen, ret, ov, cr);
}

int WSAAPI Hook_WSAEventSelect(SOCKET s, WSAEVENT ev, long mask)
{
    SOCKET ps = TabLookupPs(s);
    if (ps != INVALID_SOCKET)
    {
        TabSetEvent(s, ev, mask);
        TabApplyPending(s);
        return 0;
    }
    TabSetEvent(s, ev, mask);
    return Real_WSAEventSelect(s, ev, mask);
}

int WSAAPI Hook_WSAAsyncSelect(SOCKET s, HWND h, u_int msg, long mask)
{
    SOCKET ps = TabLookupPs(s);
    if (ps != INVALID_SOCKET)
    {
        TabSetAsync(s, h, msg, mask);
        TabApplyPending(s);
        return 0;
    }
    TabSetAsync(s, h, msg, mask);
    return Real_WSAAsyncSelect(s, h, msg, mask);
}

int WSAAPI Hook_WSAEnumNetworkEvents(SOCKET s, WSAEVENT ev, LPWSANETWORKEVENTS ne)
{
    SOCKET ps = TabLookupPs(s);
    if (ps == INVALID_SOCKET)
        return Real_WSAEnumNetworkEvents(s, ev, ne);

    if (ev) WSAResetEvent(ev);
    if (!ne) return 0;
    memset(ne, 0, sizeof(*ne));

    fd_set rd, wr, ex;
    FD_ZERO(&rd); FD_ZERO(&wr); FD_ZERO(&ex);
    FD_SET(ps, &rd); FD_SET(ps, &wr); FD_SET(ps, &ex);
    struct timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = 0;
    int rc = Real_select(0, &rd, &wr, &ex, &tv);
    if (rc > 0)
    {
        if (rd.fd_count) ne->lNetworkEvents |= FD_READ;
        if (wr.fd_count) ne->lNetworkEvents |= FD_WRITE;
        if (ex.fd_count) ne->lNetworkEvents |= FD_CLOSE;
    }
    return 0;
}

int WSAAPI Hook_getpeername(SOCKET s, struct sockaddr* name, int* namelen)
{
    struct sockaddr_storage tgt;
    int tlen = 0;
    if (cfg_enabled && TabGetPeer(s, &tgt, &tlen) && tlen > 0 && name && namelen && *namelen >= tlen)
    {
        memcpy(name, &tgt, tlen);
        *namelen = tlen;
        return 0;
    }
    return Real_getpeername(s, name, namelen);
}

void NH_HooksBindOriginals(void)
{
}










