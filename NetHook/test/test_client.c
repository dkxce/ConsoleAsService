// test_client.c - NetHook test client: plain | overlapped | nonblock | dns | udp | opts
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <stdio.h>
#include <string.h>

#pragma comment(lib, "ws2_32.lib")

static void die(const char* msg)
{
    fprintf(stderr, "FATAL: %s (err=%lu)\n", msg, GetLastError());
}

static SOCKET ConnectTarget(const char* host, int port, struct sockaddr_storage* out, int* outLen)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    char portstr[16];
    sprintf_s(portstr, sizeof(portstr), "%d", port);
    int grc = getaddrinfo(host, portstr, &hints, &res);
    if (grc != 0 || !res)
    {
        fprintf(stderr, "getaddrinfo(%s) failed: %d\n", host, grc);
        return INVALID_SOCKET;
    }

    char ip[INET_ADDRSTRLEN] = "";
    struct sockaddr_in* si = (struct sockaddr_in*)res->ai_addr;
    InetNtopA(AF_INET, &si->sin_addr, ip, sizeof(ip));
    printf("resolved %s -> %s\n", host, ip);

    if (out && outLen)
    {
        memcpy(out, res->ai_addr, res->ai_addrlen);
        *outLen = (int)res->ai_addrlen;
    }

    SOCKET s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (s == INVALID_SOCKET) { die("socket"); freeaddrinfo(res); return INVALID_SOCKET; }

    if (connect(s, res->ai_addr, (int)res->ai_addrlen) != 0)
    {
        fprintf(stderr, "connect failed: %d\n", WSAGetLastError());
        closesocket(s);
        freeaddrinfo(res);
        return INVALID_SOCKET;
    }
    freeaddrinfo(res);
    return s;
}

static int DoPlain(void)
{
    SOCKET s = ConnectTarget("example.com", 80, NULL, NULL);
    if (s == INVALID_SOCKET) return 1;

    const char* req = "GET / HTTP/1.1\r\nHost: example.com\r\nConnection: close\r\n\r\n";
    send(s, req, (int)strlen(req), 0);
    char buf[4096];
    int total = 0, n;
    while ((n = recv(s, buf, sizeof(buf), 0)) > 0) total += n;
    printf("received %d bytes\n", total);
    closesocket(s);
    return total > 0 ? 0 : 1;
}

static int DoOverlapped(void)
{
    SOCKET s = ConnectTarget("example.com", 80, NULL, NULL);
    if (s == INVALID_SOCKET) return 1;

    WSAEVENT ev = WSACreateEvent();
    OVERLAPPED ov;
    memset(&ov, 0, sizeof(ov));
    ov.hEvent = ev;

    const char* req = "GET / HTTP/1.1\r\nHost: example.com\r\nConnection: close\r\n\r\n";
    WSABUF wb;
    wb.buf = (char*)req;
    wb.len = (ULONG)strlen(req);
    DWORD sent = 0;
    int rc = WSASend(s, &wb, 1, &sent, 0, &ov, NULL);
    if (rc == SOCKET_ERROR && WSAGetLastError() == WSA_IO_PENDING)
    {
        WSAWaitForMultipleEvents(1, &ev, TRUE, 10000, FALSE);
        WSAGetOverlappedResult(s, &ov, &sent, FALSE, NULL);
    }
    printf("WSASend(overlapped) sent=%lu\n", sent);

    char buf[4096];
    WSABUF rb;
    rb.buf = buf;
    rb.len = sizeof(buf);
    DWORD recvd = 0, flags = 0;
    memset(&ov, 0, sizeof(ov));
    ov.hEvent = ev;
    rc = WSARecv(s, &rb, 1, &recvd, &flags, &ov, NULL);
    if (rc == SOCKET_ERROR && WSAGetLastError() == WSA_IO_PENDING)
    {
        WSAWaitForMultipleEvents(1, &ev, TRUE, 10000, FALSE);
        WSAGetOverlappedResult(s, &ov, &recvd, FALSE, &flags);
    }
    printf("WSARecv(overlapped) received=%lu\n", recvd);

    WSACloseEvent(ev);
    closesocket(s);
    return recvd > 0 ? 0 : 1;
}

static int DoNonBlock(void)
{
    struct sockaddr_storage tgt;
    int tlen = 0;
    SOCKET s = ConnectTarget("example.com", 80, &tgt, &tlen);
    if (s == INVALID_SOCKET) return 1;

    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    printf("socket switched to non-blocking after connect\n");

    const char* req = "GET / HTTP/1.1\r\nHost: example.com\r\nConnection: close\r\n\r\n";
    int rc = send(s, req, (int)strlen(req), 0);
    printf("send on non-blocking: rc=%d err=%d\n", rc, rc == SOCKET_ERROR ? WSAGetLastError() : 0);

    char buf[4096];
    int total = 0;
    for (int i = 0; i < 200; i++)
    {
        int n = recv(s, buf, sizeof(buf), 0);
        if (n > 0) { total += n; continue; }
        if (n == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) { Sleep(20); continue; }
        break;
    }
    printf("non-blocking received %d bytes\n", total);
    closesocket(s);
    return total > 0 ? 0 : 1;
}

static int DoDns(void)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    int rc = getaddrinfo("example.com", "80", &hints, &res);
    if (rc != 0 || !res) { fprintf(stderr, "getaddrinfo failed %d\n", rc); return 1; }

    char ip[INET_ADDRSTRLEN] = "";
    struct sockaddr_in* si = (struct sockaddr_in*)res->ai_addr;
    InetNtopA(AF_INET, &si->sin_addr, ip, sizeof(ip));
    printf("getaddrinfo returned %s\n", ip);
    BOOL fake = (strncmp(ip, "198.18.", 7) == 0 || strncmp(ip, "198.19.", 7) == 0);
    printf("fake-ip: %s\n", fake ? "YES" : "NO");

    SOCKET s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (s == INVALID_SOCKET) { freeaddrinfo(res); return 1; }
    if (connect(s, res->ai_addr, (int)res->ai_addrlen) != 0)
    {
        fprintf(stderr, "connect failed: %d\n", WSAGetLastError());
        closesocket(s); freeaddrinfo(res); return 1;
    }

    const char* req = "GET / HTTP/1.1\r\nHost: example.com\r\nConnection: close\r\n\r\n";
    send(s, req, (int)strlen(req), 0);
    char buf[4096];
    int total = 0, n;
    while ((n = recv(s, buf, sizeof(buf), 0)) > 0) total += n;
    printf("dns-mode received %d bytes\n", total);
    closesocket(s);
    freeaddrinfo(res);
    return (fake && total > 0) ? 0 : 1;
}

static int DoUdp(void)
{
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) { die("socket udp"); return 1; }

    struct sockaddr_in to;
    memset(&to, 0, sizeof(to));
    to.sin_family = AF_INET;
    to.sin_port = htons(9999);
    inet_pton(AF_INET, "127.0.0.1", &to.sin_addr);

    const char* msg = "hello-udp";
    int rc = sendto(s, msg, (int)strlen(msg), 0, (struct sockaddr*)&to, sizeof(to));
    if (rc == SOCKET_ERROR) { fprintf(stderr, "sendto failed: %d\n", WSAGetLastError()); closesocket(s); return 1; }

    char buf[1024];
    struct sockaddr_in from;
    int flen = sizeof(from);
    rc = recvfrom(s, buf, sizeof(buf), 0, (struct sockaddr*)&from, &flen);
    if (rc == SOCKET_ERROR) { fprintf(stderr, "recvfrom failed: %d\n", WSAGetLastError()); closesocket(s); return 1; }
    buf[rc] = 0;
    printf("udp reply: %s\n", buf);
    closesocket(s);
    return strncmp(buf, "echo:hello-udp", 14) == 0 ? 0 : 1;
}

static int DoOpts(void)
{
    SOCKET s = ConnectTarget("example.com", 80, NULL, NULL);
    if (s == INVALID_SOCKET) return 1;

    int one = 1;
    int rc = setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof(one));
    printf("setsockopt(TCP_NODELAY) rc=%d\n", rc);

    int val = 0;
    int len = sizeof(val);
    rc = getsockopt(s, IPPROTO_TCP, TCP_NODELAY, (char*)&val, &len);
    printf("getsockopt(TCP_NODELAY) rc=%d val=%d\n", rc, val);

    val = 0;
    len = sizeof(val);
    rc = getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&val, &len);
    printf("getsockopt(SO_ERROR) rc=%d val=%d\n", rc, val);

    u_long avail = 0;
    rc = ioctlsocket(s, FIONREAD, &avail);
    printf("ioctlsocket(FIONREAD) rc=%d avail=%lu\n", rc, avail);

    struct sockaddr_in peer;
    int plen = sizeof(peer);
    rc = getpeername(s, (struct sockaddr*)&peer, &plen);
    if (rc == 0)
    {
        char ip[INET_ADDRSTRLEN] = "";
        InetNtopA(AF_INET, &peer.sin_addr, ip, sizeof(ip));
        printf("getpeername rc=0 -> %s:%d\n", ip, ntohs(peer.sin_port));
    }
    else printf("getpeername failed %d\n", WSAGetLastError());

    closesocket(s);
    return 0;
}

static int DoNbConnect(void)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo("example.com", "80", &hints, &res) != 0 || !res) return 1;

    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) { freeaddrinfo(res); return 1; }

    WSAEVENT ev = WSACreateEvent();
    int rc = WSAEventSelect(s, ev, FD_READ | FD_WRITE | FD_CLOSE);
    printf("WSAEventSelect before connect rc=%d\n", rc);

    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);

    rc = connect(s, res->ai_addr, (int)res->ai_addrlen);
    printf("non-blocking connect rc=%d err=%d\n", rc, rc == SOCKET_ERROR ? WSAGetLastError() : 0);
    freeaddrinfo(res);
    if (rc != 0) { WSACloseEvent(ev); closesocket(s); return 1; }

    const char* req = "GET / HTTP/1.1\\r\\nHost: example.com\\r\\nConnection: close\\r\\n\\r\\n";
    { int snd = send(s, req, (int)strlen(req), 0); printf("send rc=%d err=%d", snd, snd == SOCKET_ERROR ? WSAGetLastError() : 0); }

    int total = 0;
    for (int i = 0; i < 300; i++)
    {
        DWORD w = WSAWaitForMultipleEvents(1, &ev, TRUE, 200, FALSE);
        char buf[4096];
        int n = recv(s, buf, sizeof(buf), 0);
        if (n > 0) { total += n; break; }
        int e = WSAGetLastError();
        if (n == SOCKET_ERROR && e == WSAEWOULDBLOCK)
        {
            if ((i % 50) == 0) printf("  iter=%d wait=%lu wouldblock\n", i, w);
            continue;
        }
        printf("  recv stop: n=%d err=%d wait=%lu\n", n, e, w);
        break;
    }
    printf("nbconnect received %d bytes\n", total);
    WSACloseEvent(ev);
    closesocket(s);
    return total > 0 ? 0 : 1;
}

static int DoTcpTo(const char* host, int port)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    char ps[16];
    sprintf_s(ps, sizeof(ps), "%d", port);
    if (getaddrinfo(host, ps, &hints, &res) != 0 || !res) { printf("resolve failed\n"); return 1; }
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) { freeaddrinfo(res); return 1; }
    int rc = connect(s, res->ai_addr, (int)res->ai_addrlen);
    printf("connect %s:%d rc=%d err=%d\n", host, port, rc, rc == SOCKET_ERROR ? WSAGetLastError() : 0);
    if (rc == 0) { struct sockaddr_in peer; int pl = sizeof(peer); int prc = getpeername(s, (struct sockaddr*)&peer, &pl); printf("getpeername rc=%d port=%d\n", prc, prc == 0 ? ntohs(peer.sin_port) : 0); }
    freeaddrinfo(res);
    if (rc != 0) { closesocket(s); return 1; }
    const char* m = "ping";
    send(s, m, 4, 0);
    char buf[64];
    int n = recv(s, buf, sizeof(buf), 0);
    printf("recv n=%d\n", n);
    closesocket(s);
    return n > 0 ? 0 : 1;
}
int main(int argc, char** argv)
{
    const char* mode = argc > 1 ? argv[1] : "plain";

    HMODULE h = LoadLibraryA("NetHook64.dll");
    if (!h) { die("LoadLibrary(NetHook64.dll)"); return 1; }

    typedef struct {
        DWORD size;
        BOOL Enabled, LogDebug, RemoteDns, Udp, ProxyTls, ProxyTlsInsecure, BypassLocal, LogFallback, FallbackDirect;
        int ProxyType, ProxyPort;
        char ProxyHost[256];
        char ProxyUser[128];
        char ProxyPass[128];
        char LogFile[MAX_PATH];
        char NoProxy[512];
    } NH_CONFIG_T;

    BOOL (WINAPI *pSetCfg)(const NH_CONFIG_T*) = (BOOL (WINAPI*)(const NH_CONFIG_T*))GetProcAddress(h, "NH_SetConfig");
    BOOL (WINAPI *pInit)(void) = (BOOL (WINAPI*)(void))GetProcAddress(h, "NH_Init");
    if (!pInit) { fprintf(stderr, "NH_Init not found\n"); return 1; }

    if (pSetCfg)
    {
        NH_CONFIG_T cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.size = sizeof(cfg);
        cfg.Enabled = TRUE;
        cfg.LogDebug = TRUE;
        cfg.RemoteDns = TRUE;
        cfg.Udp = TRUE;
        cfg.BypassLocal = TRUE;
        cfg.LogFallback = TRUE;
        cfg.FallbackDirect = TRUE;
        if (strcmp(mode, "fbon") == 0 || strcmp(mode, "fboff") == 0) { cfg.LogFallback = (strcmp(mode, "fbon") == 0); }
        if (strcmp(mode, "np") == 0) strcpy_s(cfg.NoProxy, sizeof(cfg.NoProxy), "192.168.177.0/24");
        if (strcmp(mode, "fdblock") == 0) cfg.FallbackDirect = FALSE;
        if (strcmp(mode, "httpsproxy") == 0)
        {
            cfg.ProxyType = 2;
            cfg.ProxyTlsInsecure = TRUE;
            cfg.ProxyPort = 8443;
        }
        else
        {
            cfg.ProxyType = 0;
            cfg.ProxyPort = 1080;
        }
        if (strcmp(mode, "fbon") == 0 || strcmp(mode, "fboff") == 0 || strcmp(mode, "fdblock") == 0) { cfg.ProxyPort = 1099; cfg.RemoteDns = FALSE; }
        if (strcmp(mode, "auth") == 0)
        {
            strcpy_s(cfg.ProxyUser, sizeof(cfg.ProxyUser), "user");
            strcpy_s(cfg.ProxyPass, sizeof(cfg.ProxyPass), "pass");
        }
        strcpy_s(cfg.ProxyHost, sizeof(cfg.ProxyHost), "127.0.0.1");
        strcpy_s(cfg.LogFile, sizeof(cfg.LogFile), "logs\\nh-[DATE]-log.txt");
        printf("NH_SetConfig -> %d\n", pSetCfg(&cfg));
    }
    else
    {
        printf("NH_SetConfig not found, using ini\n");
    }

    printf("mode=%s init=%d\n", mode, pInit());

    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) { die("WSAStartup"); return 1; }

    int rc;
    if (strcmp(mode, "overlapped") == 0) rc = DoOverlapped();
    else if (strcmp(mode, "nonblock") == 0) rc = DoNonBlock();
    else if (strcmp(mode, "dns") == 0) rc = DoDns();
    else if (strcmp(mode, "udp") == 0) rc = DoUdp();
    else if (strcmp(mode, "opts") == 0) rc = DoOpts();
    else if (strcmp(mode, "httpsproxy") == 0) rc = DoPlain();
    else if (strcmp(mode, "auth") == 0) rc = DoPlain();
    else if (strcmp(mode, "loop") == 0) rc = DoTcpTo("127.0.0.1", 9998);
    else if (strcmp(mode, "lan") == 0) rc = DoTcpTo("192.168.177.99", 9998);
    else if (strcmp(mode, "fbon") == 0) rc = DoPlain();
    else if (strcmp(mode, "fboff") == 0) rc = DoPlain();
    else if (strcmp(mode, "np") == 0) rc = DoTcpTo("192.168.177.99", 9998);
    else if (strcmp(mode, "fdblock") == 0) { rc = DoTcpTo("192.168.177.99", 9998); rc = rc == 0 ? 1 : 0; }
    else if (strcmp(mode, "nbconnect") == 0) rc = DoNbConnect();
    else rc = DoPlain();

    WSACleanup();
    printf("RESULT %s: %s\n", mode, rc == 0 ? "PASS" : "FAIL");
    return rc;
}










