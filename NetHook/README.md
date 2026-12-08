# NetHook

[RU](README.md) | [EN](README.en.md)          

DLL, которая перехватывает Winsock в чужом процессе и гонит TCP/UDP через прокси (SOCKS5 или HTTP CONNECT), включая HTTPS-прокси.

Перехват — инлайн-хуки MinHook по адресам `ws2_32.dll` и `wship6.dll`; отдельный (не системный) прокси-сокет `ps`, все операции `send/recv/select/...` над `s` перенаправляются на `ps`.

## Ключи конфигурации

`Enabled` — главный выключатель. `0` — хуки остаются установленными, но трафик идёт напрямую.

`Log` — `0` полностью выключает запись лога (файл не создаётся), `1` — включает (нужен `LogPath`).

`LogPath` — путь к логу; `[DATE]` заменяется на `yyyyMMdd` при каждой записи, каталоги создаются автоматически.

`LogDebug` / `LogFallback` — детализация: подробные события и сообщения об отказах прокси.

`RemoteDns` — резолвинг имен на стороне прокси: `getaddrinfo` возвращает fake-IP из `198.18.0.0/15`, а `connect` передаёт прокси настоящее имя (ATYP=3), локальный DNS не используется.

`Udp` — проксирование UDP через `UDP ASSOCIATE` (только SOCKS5).

`ProxyType` — `socks5` | `http` | `https` (`https` = HTTP CONNECT поверх TLS, эквивалент `http` + `ProxyTls=1`).

`ProxyTls` — TLS до прокси; `ProxyTlsInsecure` — не проверять сертификат прокси.

`BypassLocal` — не проксировать loopback (`127.0.0.0/8`, `0.0.0.0/8`, `::1`). Локальная сеть (LAN) при этом по-прежнему идёт через прокси; для исключений есть `NoProxy`.

`NoProxy` — список адресов/подсетей через запятую (CIDR или одиночный IP), которые всегда идут напрямую, без прокси. Работает для TCP и UDP.

`FallbackDirect` — что делать, если прокси недоступен: `1` — идти напрямую, `0` — блокировать соединение (`WSAECONNREFUSED`), чтобы трафик не утёк мимо прокси.

## Структура проекта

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

## Сборка

Visual Studio 2022 — C++ (MSBuild v143). Проще всего через `build.cmd` — он собирает обе платформы:

```bat
build.cmd            :: Release, x64 + Win32
build.cmd Debug      :: Debug, x64 + Win32
```

Вручную платформа указывается явно, одной командой собирается одна платформа:

```bat
MSBuild.exe NetHook.sln /t:NetHook;Injector /p:Configuration=Release /p:Platform=x64
MSBuild.exe NetHook.sln /t:NetHook;Injector /p:Configuration=Release /p:Platform=Win32
```

Без `/p:Platform` MSBuild берёт платформу решения по умолчанию — `Any CPU`, а она для C++-проектов замаплена на x64, поэтому получится только x64.

Пути вывода одинаковы и при сборке решения, и при сборке отдельного `.vcxproj` (`OutDir` привязан к файлу проекта, а не к `$(SolutionDir)`).

| Платформа | DLL | Инжектор |
|---|---|---|
| x64 | `bin\x64\Release\NetHook64.dll` | `NetHook64Inject.exe` |
| Win32 | `bin\Win32\Release\NetHook32.dll` | `NetHook32Inject.exe` |

Разрядность DLL и инжектора должна совпадать с целевым процессом.

## Что перехватывается

| Группа | Функции |
|---|---|
| Соединение | `connect`, `WSAConnect` |
| Поток TCP | `send`, `recv`, `WSASend`, `WSARecv`, `WSASendTo`, `WSARecvFrom`, `WSAGetOverlappedResult` |
| UDP | `sendto`, `recvfrom`, `WSASendTo`, `WSARecvFrom` (через SOCKS5 UDP ASSOCIATE) |
| Ожидание | `select`, `WSAEventSelect`, `WSAAsyncSelect`, `WSAEnumNetworkEvents` |
| DNS | `getaddrinfo`, `GetAddrInfoW` (fake-IP + remote DNS) |
| Опции | `setsockopt`, `getsockopt`, `ioctlsocket`, `WSAIoctl`, `getpeername` |
| Закрытие | `closesocket`, `shutdown` |

Всего 24 хука. Прокси: SOCKS5 (метод выбирается из `[no-auth, user/pass]`), HTTP CONNECT и HTTPS-прокси (HTTP CONNECT внутри TLS через SChannel).

## Как работает

1. `NH_Init` (или автоинициализация при загрузке) читает конфиг, поднимает MinHook и ставит хуки в `ws2_32.dll` / `wship6.dll`.
2. `connect(s, target)`:
   - определяется тип сокета (`SO_TYPE`);
   - для TCP: открывается соединение с прокси, выполняется рукопожатие SOCKS5 (`CONNECT`, с логином/паролем при необходимости) или HTTP (`CONNECT`), затем `s` привязывается к `ps` и возвращается `0`;
   - для UDP: выполняется `UDP ASSOCIATE`, запоминается relay-адрес.
3. Вызовы `send/recv/...` над отслеживаемым `s` переписываются на `ps`; для UDP пакеты заворачиваются в SOCKS5 UDP-заголовок и разворачиваются обратно.
4. Remote DNS: имена получают адрес из `198.18.0.0/15`, `connect` передаёт прокси имя, а локальный DNS не спрашивается.
5. События сокетов: `WSAEventSelect` / `WSAAsyncSelect` эмулируются через `select`; `WSAEnumNetworkEvents` синтезирует события по готовности, поэтому асинхронный код работает без изменений.

## NH_SetConfig

Конфиг можно передать явно, без ini:

```c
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

Если `NH_SetConfig` вызван, ini не читается. `NH_GetConfig` возвращает текущие значения. Экспорты: `NH_Init`, `NH_SetConfig`, `NH_GetConfig`, `NH_ReloadConfig`, `NH_IsEnabled`, `NH_SetEnabled`, `NH_GetProxyPort`.

## Конфигурация через ini

`NetHook.ini` ищется рядом с exe целевого процесса:

```ini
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

`ProxyType=https` эквивалентен `ProxyType=http` + `ProxyTls=1`.
Логин/пароль работают для SOCKS5 (метод 0x02) и для HTTP/HTTPS (`Proxy-Authorization: Basic`).

`Log=0` выключает запись целиком: ни `Config loaded`, ни события в файл не попадают.

## Инжектор

```bat
NetHook64Inject.exe 1234                                  ; конфиг из NetHook.ini рядом с exe цели
NetHook64Inject.exe notepad.exe C:\path\NetHook64.dll     ; то же, свой путь к DLL
NetHook64Inject.exe 1234 C:\path\NetHook64.dll LogPath=logs\nh-[DATE]-log.txt FallbackDirect=0
```

Правило: есть хотя бы одна пара `key=value` — конфиг берётся из аргументов и передаётся через `NH_SetConfig`; пар нет — DLL читает свой `NetHook.ini` (рядом с exe целевого процесса).

Внутри: `CreateRemoteThread` + `LoadLibraryA`, затем поиск базы загруженного модуля и вызов `NH_SetConfig`/`NH_Init` по RVA. Нужны права администратора для чужих процессов.

## Тесты (test)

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

`test_client` загружает DLL и вызывает `NH_SetConfig`, ini не читает.
Каждый режим печатает `RESULT <режим>: PASS|FAIL`; прокси-скрипты пишут `socks.log` с записями вида `CONNECT example.com:80 (domain)`, `UDP ...`.

## Интеграция с ConsoleAsService

`ConsoleAsService` умеет запускать целевой exe под NetHook-прокси напрямую, без ручного
инжектора:

- при сборке C#-проекта `BuildCSClass.py` вшивает `NetHook64/32.dll` и оба инжектора
  в `ConsoleAsService\FileStorage.cs` (Base64-ресурсы);
- если в YAML сервиса задан блок `NetHook:` c `Enabled: true`, процесс запускается в
  **suspended**-режиме (`CREATE_SUSPENDED`), по PE-заголовку определяется разрядность
  (`UniversalExeDetector`) и в приостановленный процесс инжектируется нужная DLL
  конфигурацией из аргументов; затем поток возобновляется;
- лог NetHook идёт в `logs\<exe>-<serviceName>-NetHook-[DATE]-log.txt`.

Подробности — в [ConsoleAsService/README.md](../ConsoleAsService/README.md).

## Ограничения

- **QUIC/HTTP3** (UDP:443) не проксируется: приложение уходит напрямую, если не отключить QUIC.
- **UDP + TLS-прокси / HTTP-прокси**: UDP ASSOCIATE есть только в SOCKS5; при `ProxyTls=1` UDP-пакеты идут напрямую.
- **Overlapped UDP** реализован через `select` + `OVERLAPPED`; полноценный IOCP-сценарий для UDP не поддерживается.
- **`WSADuplicateSocket`** не отслеживается: сокет, переданный в другой процесс, теряет привязку.
- Приложения без Winsock (Chromium network stack, собственный стек) не перехватываются.
- Защищённые процессы (PPL, например антивирусы) инжектятся только с соответствующими правами.
- TLS до прокси не проверяет цепочку доверия в некоторых конфигурациях; при самоподписанном сертификате нужен `ProxyTlsInsecure=1`.

## Лицензии

- MinHook — BSD-3-Clause, © 2009-2021 Tsuda Kageyu.
- NetHook — учебный код, используйте на свой риск.
