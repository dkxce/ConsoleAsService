# NetHookok

[RU](README.md) | [EN](README.en.md)

DLL, which intercepts Winsock in someone else’s process and drives TCP/UDP through proxy (SOCKS5 or HTTP CONNECT), including HTTPS proxy.

Intercept - MinHook online hooks at addresses`ws2_32.dll` и `wship6.dll`Separate (non-systemic) proxy socket`ps`all operations`send/recv/select/...`above`s`redirect`ps`.

## Configuration keys

`Enabled`- the main switch.`0`Hooks remain set, but traffic is direct.

`Log` — `0`completely disables log entry (file is not created),`1`- includes (needed)`LogPath`).

`LogPath`- the path to the log;`[DATE]`substitute`yyyyMMdd`For each record, directories are created automatically.

`LogDebug` / `LogFallback`Details: Detailed events and reports of proxy failures.

`RemoteDns`Resolving names on the proxy side:`getaddrinfo`returns fake-IP from`198.18.0.0/15`eh`connect`Transmitting a proxy name (ATYP=3), local DNS is not used.

`Udp`Proxy UDP through`UDP ASSOCIATE`(SOCKS5 only).

`ProxyType` — `socks5` | `http` | `https` (`https`= HTTP CONNECT over TLS, equivalent`http` + `ProxyTls=1`).

`ProxyTls`- TLS to proxy;`ProxyTlsInsecure`Do not check the proxy certificate.

`BypassLocal`- Do not proxify the loopback (`127.0.0.0/8`, `0.0.0.0/8`, `::1`). The local area network (LAN) still goes through a proxy; there are exceptions.`NoProxy`.

`NoProxy`A list of comma addresses/subnets (CIDR or single IP) that always go directly without a proxy. It works for TCP and UDP.

`FallbackDirect`What to do if the proxy is not available:`1`- go straight,`0`- block the connection (`WSAECONNREFUSED`) so that traffic does not leak past the proxy.

## Structure of the project

```
NetHook/
  NetHook.sln            решение (DLL + инжектор)
  NetHook/
    NetHook.h            типы, NH_CONFIG, прототипы
    NetHookConfig.h      NH_CONFIG (общий с инжектором)
    NetHook.c            конфиг, логи, SOCKS5/HTTP-рукопожатия, UDP ASSOCIATE, fake-DNS
    hooks.c              реестр сокетов и все хуки
    dllmain.c            DllMain и таблица хуков
    tls.c                TLS-клиент до прокси (SChannel)
    exports.c            NH_Init / NH_SetConfig / NH_GetConfig / ...
    NetHook.ini          пример конфига
    NetHook.def          список экспортов
  Injector/inject.c      NetHookXXInject.exe
  test/                  стенд (test_client.c, proxy_socks5.py, proxy_https.py, сертификаты)
  BuildCSClass/          BuildCSClass.py — генерирует ConsoleAsService\FileStorage.cs
                         (вшивает NetHookXX.dll и инжекторы в C# ресурсы)
  build.cmd              сборка обеих платформ (x64 + Win32)
  third_party/minhook/   MinHook v1.3.3 (BSD-3)
```

## Assembly

Visual Studio 2022 – C++ (MSBuild v143) Easier through`build.cmd`It collects both platforms:

```
build.cmd            :: Release, x64 + Win32
build.cmd Debug      :: Debug, x64 + Win32
```

Manual platform is clearly indicated, one team is going to one platform:

```
MSBuild.exe NetHook.sln /t:NetHook;Injector /p:Configuration=Release /p:Platform=x64
MSBuild.exe NetHook.sln /t:NetHook;Injector /p:Configuration=Release /p:Platform=Win32
```

No`/p:Platform`MSBuild takes the default solution platform.`Any CPU`For C++ projects, it is written in x64, so you only get x64.

The output paths are the same when assembling a solution, and when assembling a separate`.vcxproj` (`OutDir`bound to the project file, not to`$(SolutionDir)`).

| Platform | DLL | Injector |
| --- | --- | --- |
| x64 | `bin\x64\Release\NetHook64.dll` | `NetHook64Inject.exe` |
| Win32 | `bin\Win32\Release\NetHook32.dll` | `NetHook32Inject.exe` |

The bit size of the DLL and injector should match the target process.

## What's intercepted

| Group | Functions |
| --- | --- |
| Connection | `connect`, `WSAConnect` |
| TCP flow | `send`, `recv`, `WSASend`, `WSARecv`, `WSASendTo`, `WSARecvFrom`, `WSAGetOverlappedResult` |
| UDP | `sendto`, `recvfrom`, `WSASendTo`, `WSARecvFrom`(via SOCKS5 UDP ASSOCIATE) |
| Waiting. | `select`, `WSAEventSelect`, `WSAAsyncSelect`, `WSAEnumNetworkEvents` |
| DNS | `getaddrinfo`, `GetAddrInfoW`(fake-IP + remote DNS) |
| Options. | `setsockopt`, `getsockopt`, `ioctlsocket`, `WSAIoctl`, `getpeername` |
| Closure | `closesocket`, `shutdown` |

Only 24 hooks. Proxy: SOCKS5 (method selected from`[no-auth, user/pass]`HTTP CONNECT and HTTPS proxy (HTTP CONNECT inside TLS via SChannel).

## How it works

1. `NH_Init`(or auto-initiation at boot) reads config, picks up MinHook and puts hooks in`ws2_32.dll` / `wship6.dll`.
2. `connect(s, target)`:
3. determine the type of socket (`SO_TYPE`);
4. for TCP: Opens a connection to the proxy, SOCKS5 handshake is performed`CONNECT`, with a login / password if necessary) or HTTP (`CONNECT`then`s`bond`ps`comes back`0`;
5. for UDP: executed`UDP ASSOCIATE`I remember the relay address.
6. Challenges`send/recv/...`traceable`s`write down`ps`For UDP, packets are wrapped in a SOCKS5 UDP header and reversed.
7. Remote DNS: Names get an address from`198.18.0.0/15`, `connect`The proxy name is transmitted and the local DNS is not requested.
8. Socket events:`WSAEventSelect` / `WSAAsyncSelect`emulate`select`; `WSAEnumNetworkEvents`It synthesizes events on readiness, so the asynchronous code works unchanged.

## NH SetConfigig.

Config can be transmitted explicitly, without ini:

```
#include "NetHook.h"

NH_CONFIG cfg;
memset(&cfg, 0, sizeof(cfg));
cfg.size = sizeof(cfg);
cfg.Enabled = TRUE;
cfg.LogDebug = TRUE;
cfg.LogFallback = TRUE;
cfg.FallbackDirect = TRUE;
cfg.RemoteDns = TRUE;
cfg.Udp = TRUE;
cfg.BypassLocal = TRUE;
cfg.ProxyType = 0;            // 0 = SOCKS5, 1 = HTTP CONNECT, 2 = HTTPS (HTTP CONNECT over TLS)
cfg.ProxyPort = 1080;
cfg.ProxyTls = FALSE;         // TRUE — TLS до прокси (обычно с ProxyType = 2)
cfg.ProxyTlsInsecure = FALSE; // TRUE — не проверять сертификат прокси
strcpy_s(cfg.ProxyHost, sizeof(cfg.ProxyHost), "127.0.0.1");
strcpy_s(cfg.ProxyUser, sizeof(cfg.ProxyUser), "");   // логин (SOCKS5 / Basic)
strcpy_s(cfg.ProxyPass, sizeof(cfg.ProxyPass), "");   // пароль
strcpy_s(cfg.LogPath, sizeof(cfg.LogPath), "logs\\NetHook-[DATE]-log.txt");
strcpy_s(cfg.NoProxy, sizeof(cfg.NoProxy), "192.168.177.0/24,10.0.0.0/8");

NH_SetConfig(&cfg);
NH_Init();
```

If`NH_SetConfig`Called, ini can't read.`NH_GetConfig`Returns the current values. Exports:`NH_Init`, `NH_SetConfig`, `NH_GetConfig`, `NH_ReloadConfig`, `NH_IsEnabled`, `NH_SetEnabled`, `NH_GetProxyPort`.

## Configuration via ini

`NetHook.ini`Searched next to the target process exe:

```
[NetHook]
Enabled=1
Log=1
LogDebug=1
LogFallback=1
FallbackDirect=1
RemoteDns=1
Udp=1
NoProxy=192.168.177.0/24,10.0.0.0/8
ProxyType=socks5        ; socks5 | http | https
ProxyTls=0              ; 1 — TLS до прокси
ProxyTlsInsecure=0      ; 1 — не проверять сертификат прокси
BypassLocal=1
ProxyHost=127.0.0.1
ProxyPort=1080
ProxyUser=
ProxyPass=
LogPath=logs\NetHook-[DATE]-log.txt
```

`ProxyType=https`equivalent`ProxyType=http` + `ProxyTls=1`.
Login / password works for SOCKS5 (method 0x02) and for HTTP / HTTPPS.`Proxy-Authorization: Basic`).

`Log=0`turn off the entire recording: neither`Config loaded`There are no events in the file.

## Injector

```
NetHook64Inject.exe 1234                                  ; конфиг из NetHook.ini рядом с exe цели
NetHook64Inject.exe notepad.exe C:\path\NetHook64.dll     ; то же, свой путь к DLL
NetHook64Inject.exe 1234 C:\path\NetHook64.dll LogPath=logs\nh-[DATE]-log.txt FallbackDirect=0
```

Rule: There is at least one pair`key=value`Config is taken from arguments and transmitted through`NH_SetConfig`; no pair - DLL reads its`NetHook.ini`(Next to the target process).

Inside:`CreateRemoteThread` + `LoadLibraryA`, then search for the base of the loaded module and call`NH_SetConfig`/`NH_Init`RVA. Administrator rights are required for other processes.

## Tests (test)

```
python proxy_socks5.py           # SOCKS5 на 1080 (+ UDP echo на 9999)
python proxy_https.py            # HTTPS-прокси (TLS + CONNECT) на 8443

test_client.exe plain            # TCP через прокси
test_client.exe overlapped       # WSASend/WSARecv + WSAGetOverlappedResult
test_client.exe nbconnect        # WSAEventSelect + неблокирующий connect
test_client.exe dns              # fake-IP + remote DNS
test_client.exe udp              # UDP ASSOCIATE
test_client.exe opts             # setsockopt/getsockopt/ioctlsocket/getpeername
test_client.exe nonblock         # неблокирующий сокет после connect
test_client.exe auth             # SOCKS5 с логином/паролем
test_client.exe loop             # loopback (BypassLocal)
test_client.exe lan              # локальная сеть через прокси
test_client.exe np               # NoProxy — напрямую
test_client.exe fdblock          # FallbackDirect=0 — отказ
test_client.exe fbon             # FallbackDirect=1 — напрямую
test_client.exe fboff            # FallbackDirect=0 + NoProxy — напрямую
```

`test_client`loading the DLL and calling`NH_SetConfig`I don't read it.
Every regime prints`RESULT <режим>: PASS|FAIL`; proxy scripts are written`socks.log`noteable`CONNECT example.com:80 (domain)`, `UDP ...`.

## Integration with ConsoleAsService

`ConsoleAsService`can run the target exe under NetHook proxy directly, without manual
injector:

* when assembling a C# project`BuildCSClass.py`stitch`NetHook64/32.dll`and both
  into`ConsoleAsService\FileStorage.cs`(Base64 resources);
* If the YAML service has a block`NetHook:` c `Enabled: true`The process starts in**suspended**-Mode.`CREATE_SUSPENDED`), the PE header determines the bit
  ?`UniversalExeDetector`) and the required DLL is injected into the suspended process
  Configuration of arguments; then the flow resumes.
* NetHook log goes into`logs\<exe>-<serviceName>-NetHook-[DATE]-log.txt`.

Details - in[ConsoleAsService/README. md](../ConsoleAsService/README.md).

## Limitations

* **QUIC/HTTP3**(UDP:443) is not proxized: the application leaves directly unless the QUIC is disabled.
* **UDP + TLS proxy / HTTP proxy**UDP ASSOCIATE is only available in SOCKS5.`ProxyTls=1`UDP packets go directly.
* **Overlapped UDP**implemented`select` + `OVERLAPPED`A full IOCP script for UDP is not supported.
* **`WSADuplicateSocket`**not tracked: a socket transferred to another process loses its binding.
* Applications without Winsock (Chromium network stack) are not intercepted.
* Secure processes (PPLs, such as antiviruses) are only injected with appropriate rights.
* TLS before proxy does not check the chain of trust in some configurations; a self-signed certificate`ProxyTlsInsecure=1`.

## Licenses

* MinHook — BSD-3-Clause, © 2009-2021 Tsuda Kageyu.
* NetHook is a training code, use it at your own risk.