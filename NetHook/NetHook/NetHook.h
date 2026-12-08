#pragma once

#define WIN32_LEAN_AND_MEAN
#define _WINSOCK_DEPRECATED_NO_WARNINGS
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <wincrypt.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "crypt32.lib")

#include "MinHook.h"
#include "NetHookConfig.h"

#define NH_MAX_SOCKS 512
#define NH_MAX_FAKE 256
#define NH_FAKE_BASE 0xC6120000u

extern BOOL cfg_enabled;
extern BOOL cfg_log_debug;
extern BOOL cfg_remote_dns;
extern BOOL cfg_udp;
extern BOOL cfg_explicit;
extern BOOL cfg_proxy_tls;
extern BOOL cfg_proxy_tls_insecure;
extern BOOL cfg_bypass_local;
extern BOOL cfg_log_fallback;
extern BOOL cfg_fallback_direct;
BOOL NH_IsNoProxy(const struct sockaddr* sa);
void ParseNoProxy(const char* list);
void NH_Fallback(const char* fmt, ...);
extern int  cfg_proxy_type;
extern char cfg_proxy_host[256];
extern int  cfg_proxy_port;
extern char cfg_proxy_user[128];
extern char cfg_proxy_pass[128];
extern char cfg_log_path[MAX_PATH];

typedef int   (WSAAPI *FnConnect)(SOCKET, const struct sockaddr*, int);
typedef int   (WSAAPI *FnWSAConnect)(SOCKET, const struct sockaddr*, int, LPWSABUF, LPWSABUF, LPQOS, LPQOS);
typedef int   (WSAAPI *FnClosesocket)(SOCKET);
typedef int   (WSAAPI *FnSend)(SOCKET, const char*, int, int);
typedef int   (WSAAPI *FnRecv)(SOCKET, char*, int, int);
typedef int   (WSAAPI *FnSendTo)(SOCKET, const char*, int, int, const struct sockaddr*, int);
typedef int   (WSAAPI *FnRecvFrom)(SOCKET, char*, int, int, struct sockaddr*, int*);
typedef int   (WSAAPI *FnShutdown)(SOCKET, int);
typedef int   (WSAAPI *FnSelect)(int, fd_set*, fd_set*, fd_set*, const struct timeval*);
typedef int   (WSAAPI *FnWSASend)(SOCKET, LPWSABUF, DWORD, LPDWORD, DWORD, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE);
typedef int   (WSAAPI *FnWSARecv)(SOCKET, LPWSABUF, DWORD, LPDWORD, LPDWORD, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE);
typedef int   (WSAAPI *FnWSASendTo)(SOCKET, LPWSABUF, DWORD, LPDWORD, DWORD, const struct sockaddr*, int, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE);
typedef int   (WSAAPI *FnWSARecvFrom)(SOCKET, LPWSABUF, DWORD, LPDWORD, LPDWORD, struct sockaddr*, LPINT, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE);
typedef BOOL  (WSAAPI *FnWSAGetOverlappedResult)(SOCKET, LPWSAOVERLAPPED, LPDWORD, BOOL, LPDWORD);
typedef int   (WSAAPI *FnGetAddrInfoA)(PCSTR, PCSTR, const ADDRINFOA*, PADDRINFOA*);
typedef int   (WSAAPI *FnGetAddrInfoW)(PCWSTR, PCWSTR, const ADDRINFOW*, PADDRINFOW*);
typedef int   (WSAAPI *FnSetsockopt)(SOCKET, int, int, const char*, int);
typedef int   (WSAAPI *FnGetsockopt)(SOCKET, int, int, char*, int*);
typedef int   (WSAAPI *FnIoctlsocket)(SOCKET, long, u_long*);
typedef int   (WSAAPI *FnWSAIoctl)(SOCKET, DWORD, LPVOID, DWORD, LPVOID, DWORD, LPDWORD, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE);
typedef int   (WSAAPI *FnWSAEventSelect)(SOCKET, WSAEVENT, long);
typedef int   (WSAAPI *FnWSAAsyncSelect)(SOCKET, HWND, u_int, long);
typedef int   (WSAAPI *FnWSAEnumNetworkEvents)(SOCKET, WSAEVENT, LPWSANETWORKEVENTS);

extern FnConnect Real_connect;
extern FnWSAConnect Real_WSAConnect;
extern FnClosesocket Real_closesocket;
extern FnSend Real_send;
extern FnRecv Real_recv;
extern FnSendTo Real_sendto;
extern FnRecvFrom Real_recvfrom;
extern FnShutdown Real_shutdown;
extern FnSelect Real_select;
extern FnWSASend Real_WSASend;
extern FnWSARecv Real_WSARecv;
extern FnWSASendTo Real_WSASendTo;
extern FnWSARecvFrom Real_WSARecvFrom;
extern FnWSAGetOverlappedResult Real_WSAGetOverlappedResult;
extern FnGetAddrInfoA Real_getaddrinfo;
extern FnGetAddrInfoW Real_GetAddrInfoW;
extern FnSetsockopt Real_setsockopt;
extern FnGetsockopt Real_getsockopt;
extern FnIoctlsocket Real_ioctlsocket;
extern FnWSAIoctl Real_WSAIoctl;
extern FnWSAEventSelect Real_WSAEventSelect;
extern FnWSAAsyncSelect Real_WSAAsyncSelect;
extern FnWSAEnumNetworkEvents Real_WSAEnumNetworkEvents;

void NH_Log(const char* fmt, ...);
void NH_Debug(const char* fmt, ...);
BOOL NH_LoadConfig(const char* iniPath);

__declspec(dllexport) BOOL WINAPI NH_SetConfig(const NH_CONFIG* cfg);
__declspec(dllexport) BOOL WINAPI NH_GetConfig(NH_CONFIG* cfg);
void NH_ApplyConfig(const NH_CONFIG* cfg);

__declspec(dllexport) BOOL WINAPI NH_Init(void);
void NH_DoInit(void);
extern volatile LONG g_nhInitDone;
extern volatile LONG g_nhInitFailed;

int NH_SockAddrToString(const struct sockaddr* sa, char* buf, int bufLen);
BOOL NH_SockAddrIsIpLiteral(const struct sockaddr* sa);

typedef struct TlsConn TlsConn;
TlsConn* NH_TlsCreate(SOCKET s);
BOOL NH_TlsHandshake(TlsConn* t, const char* host, BOOL insecure);
int  NH_TlsSend(TlsConn* t, const char* buf, int len);
int  NH_TlsRecv(TlsConn* t, char* buf, int len);
BOOL NH_TlsHasData(TlsConn* t);
void NH_TlsFree(TlsConn* t);

SOCKET NH_ConnectViaProxy2(const struct sockaddr* target, const char* hostName, TlsConn** outTls);
SOCKET NH_UdpAssociate(const char* hostName, const struct sockaddr* target,
    struct sockaddr_storage* relay, int* relayLen, SOCKET* ctrl);

BOOL NH_FakeDnsAdd(const char* host, DWORD ipNetOrder);
BOOL NH_FakeDnsLookup(DWORD ipNetOrder, char* host, int hostLen);
DWORD NH_FakeDnsNextIp(void);
BOOL NH_IsIpLiteralStr(const char* s);
BOOL NH_IsLocalAddress(const struct sockaddr* sa);










