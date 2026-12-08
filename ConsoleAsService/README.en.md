# ConsoleAsService

[RU](README.md) | [EN](README.en.md)

Windows Wrapping Service (.NET Framework 4.8.1, C#) – Console as a Service`ConsoleAsService.exe`Can manage multiple Windows services running
arbitrary console applications (bots, scripts, agents) with output interception,
Logging, autorestart, graceful-stop, priority/core,
sound suppression and optional proxing through**NetHookok**.

Services are configured with YAML files, multiple services from one exe, configuration
The established service is kept in the register.

---

## Contents

1. [Opportunities](#возможности)
2. [Structure of the project](#структура-проекта)
3. [Assembly](#сборка)
4. [Quick start.](#быстрый-старт)
5. [YAML configuration format](#формат-yaml-конфигурации)
6. [Launch modes](#режимы-запуска)
7. [Launch, priority, core, Mute](#запуск-приоритет-ядра-mute)
8. [Service menu](#меню-службы)
9. [Register](#реестр)
10. [Logs.](#логи)
11. [Stop the process (StopMethod)](#остановка-процесса-stopmethod)
12. [Environmental Variables (EnvFile)](#переменные-окружения-envfile)
13. [Restart policy](#политика-перезапуска)
14. [NetHook (traffic proxies)](#nethook-проксирование-трафика)
15. [Frequent questions](#частые-вопросы)

---

## Opportunities

* One exe =**manager**(interactive console menu) and**service**(mode)`--serviceName=<SystemName>`).
* Several services from one exe, each has its own YAML and registry configuration.
* Run any exe/script with arguments.
* Intercept stdout/stderr and write to the log file`RedirectStdIO`).
* Autorestart when falling with a delay (`RestartDelayMs`) and limit of attempts
  ?`RestartMaxTries`).
* Graceful-stop by bit mask methods (`StopMethod`): WM CLOSE
  Ctrl+Break/C → Terminate → KillTree
* Environment variables from the file (`EnvFile`).
* Console mode without log file (`Run Console (Current View/New View)`).
* Rotation of logs by day, auto-cleaning of old`LogDays`).
* Service status review (start/stop/restart/state)
* Priority of the process (`PriorityClass`) and kernel binding (`ProcessorAffinity`).
* Silence of the sound of the process`Mute`) via the Windows Audio Session API.
* **NetHookok**Optional TCP/UDP proxies of arbitrary exe
  SOCKS5/HTTP/HTTPS proxy (injection into a suspended process at start).

---

## Structure of the project

```
ConsoleAsService/
├── ConsoleAsService.csproj    # .NET Framework 4.8.1, WinExe, OutputPath ..\python\dist\,
│                              # PreBuildEvent -> ..\..\NetHook\build.cmd
├── Program.cs                 # точка входа, ConsoleHelper, StopSignals, ConsoleMenu,
│                              # ServiceLauncher, ServiceManager (реестр/службы/процессы),
│                              # LogWriter, инсталлеры, меню, NetHook-интеграция
├── SvcConfig.cs               # модель YAML ConsoleAsService: v1, YamlConfigReader,
│                              # NetHookOptions
├── AudioMuter.cs              # заглушение аудио процесса (ISimpleAudioVolume)
├── UniversalExeDetector.cs    # определение разрядности/типа exe по PE-заголовку
├── SuspendedProcessLauncher.cs# запуск процесса с CREATE_SUSPENDED (CreateProcess + pipes)
├── FileStorage.cs             # СГЕНЕРИРОВАН: вшитые бинарники NetHook (NetHook64/32.dll,
│                              # инжекторы) в виде Base64-ресурсов
├── App.config
├── app.manifest               # asInvoker
├── Properties/AssemblyInfo.cs
└── README.md / README.png
```

`FileStorage.cs`scripted`NetHook\BuildCSClass\BuildCSClass.py`(when building a C# project) and sews fresh NetHook artifacts.

Assembly puts exe in`python\dist\ConsoleAsService.exe`(general exe catalogue of the project).

---

## Assembly

Visual Studio 2022 (or Build Tools) with .NET Framework 4.8.1 SDK
and workload "C++" (to build NetHook). When assembling a C# project automatically
launch`NetHook\build.cmd`(PreBuildEvent) Collects NetHook DLL and
Injectors for x64 and Win32`BuildCSClass.py`generate`FileStorage.cs`with sewn binaries, and compiled itself`ConsoleAsService.exe`.

```
"C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe" \
  ConsoleAsService\ConsoleAsService.csproj /p:Configuration=Release /t:Build /v:minimal /nologo
```

Result:`python\dist\ConsoleAsService.exe`.

> If exe is busy with a running service, copying will fail (MSB3026/MSB3027):
> stop the service before assembly, or copy manually from`ConsoleAsService\obj\Release\`.

---

## Quick start.

1. Put together a project (see above).
2. Launch it.`ConsoleAsService.exe`Manual (preferably from the administrator if you are a
   establish services).
3. If not,`.yml`headlined`ConsoleAsService: v1`the program will create`default_config.yml`with default service.
4. Edit YAML under your exe (see below).[format](#формат-yaml-конфигурации)).
5. On the main menu:**File settings**Select the file → Select the service →**Install Service**.
6. Then**Start service**. Appendix output is written in`logs\`(see para.[Logs.](#логи)).

---

## YAML configuration format

Valid YAML:

* the first empty line - the title`ConsoleAsService: v1`;
* Next at zero indentation - service keys`<Ключ>:`for example`Service001:`);
* service parameters - with a gap of 2;
* block`NetHook:`- with indentation 2, its parameters - with indentation 4.

### Service fields

| Field. | Type | Shut up. | Description |
| --- | --- | --- | --- |
| `ConfigName` | string | — | config |
| `SystemName` | string | — | Windows service name |
| `DisplayName` | string | — | servicename |
| `Description` | string | — | description |
| `Executable` | string | — | Exe to run (path or name in the service/host folder) |
| `Arguments` | string | — | command line arguments for exe |
| `LogDays` | int | `7` | Storage period of logs, days (0/absence → 7) |
| `RedirectStdIO` | bool | `true` | intercept stdout/stderr and log |
| `StopWaitMs` | int | `5000` | How long to wait for the process after the stop step |
| `StopKillTree` | bool | `true` | Final Falback: Killing the Process Tree |
| `StopMethod` | int | `15` | bitmask of stopping methods (see below) |
| `RestartDelayMs` | int | `1000` | pause between restarts, ms. |
| `RestartMaxTries` | int | `int.MaxValue` | limit of consecutive unsuccessful launches (0/no limit) |
| `EnvFile` | string | — | file with environment variables (see below) |
| `PriorityClass` | string | `Normal` | priority of the process:`Idle`, `BelowNormal`, `Normal`, `AboveNormal`, `High`, `RealTime` |
| `ProcessorAffinity` | hex/dec | `0`(all nuclei) | kernel bitmask, e.g.`0xFF`(up to 8 cores),`0x03`(first two);`0`/not specified = all cores of the system |
| `Mute` | bool | `false` | silence the audio of the running process |
| `NetHook` | block | — | NetHook proxy parameters (see para.[section](#nethook-проксирование-трафика)) |

### Example

```
ConsoleAsService: v1
max_user_bot:
  ConfigName: Main
  SystemName: MaxBotTuyaNarodmonService
  DisplayName: MaxBotTuyaNarodmon Service
  Description: dkxce Max Bot (max_user_bot Tuya) Narodmon Sender
  Executable: max_user_bot.exe
  Arguments: ''
  LogDays: 7
  RedirectStdIO: true
  StopWaitMs: 5000
  StopKillTree: true
  StopMethod: 15
  RestartDelayMs: 1000
  RestartMaxTries: 2147483647
  EnvFile: 'env.txt'
  PriorityClass: High
  ProcessorAffinity: 0xFF
  Mute: true
  NetHook:
    Enabled: true
    Log: true
    LogDebug: false
    LogFallback: true
    FallbackDirect: true
    NoProxy: '192.168.0.0/24,10.0.0.0/24,10.0.0.1'
    RemoteDns: false
    Udp: false
    ProxyType: socks5
    ProxyTls: false
    ProxyTlsInsecure: false
    BypassLocal: true
    ProxyHost: 127.0.0.1
    ProxyPort: 1080
    ProxyUser: ''
    ProxyPass: ''
    # Dll: C:\path\to\NetHook64.dll   # необязательно, свой путь к DLL
```

If not,`.yml`created`default_config.yml`with the same fields (service)`MaxBotTuyaNarodmonService`).

---

## Launch modes

### 1. Console (UserInteractive)

Manual launch:

1. The console (UTF-8) is initialized.
2. Scanned.`*.yml`in the current folder with a valid header; if there are none,
   created`default_config.yml`.
3. Main menu:
4. **File settings**list`.yml`+ "Load settings from file" (selecting a file from the file)
   navigation on folders / disks:`[..]`, `[drive] X:\`, `[dir]`, `[yml]`).
5. **Installed services**Services established by the utility (by`hint`v2),
   format`<DisplayName> (<SystemName>)`.
6. Everywhere.`Back` и `Exit`.
7. A service menu is opened for the selected service. If the chosen YAML is exactly
   One service - its menu opens immediately.

### 2. Windows mode of service

The established service shall have`ImagePath`type:

```
"C:\...\ConsoleAsService.exe" "--serviceName=<SystemName>"
```

At start of service:

1. Register value is read`ServiceAsConsole`service is clean
   YAML fragment.
2. Parses in`ServiceItem`.
3. Launched.`ServiceLauncher`- cycle:`RunConsole`Waiting for the exit
   restart policy.

---

## Launch, priority, core, Mute

### How the process starts

Prix`RedirectStdIO: true`process`CreateProcess`forward
stdout/stderr in pipes. Prix`NetHook.Enabled: true`used**suspended-launch**:
process`CREATE_SUSPENDED`before the flow is resumed.
NetHook, and only then the stream starts (see below).[NetHookok](#nethook-проксирование-трафика)).

Prix`RedirectStdIO: false`process is started in the usual way; in service mode
He is still waiting (through him).`Process.WaitForExit`), therefore the restart policy
It works in both modes.

After the start of the process is applied`PriorityClass`, `ProcessorAffinity` и `Mute`(function)`ApplyProcessCaps`), in all launch modes.

### Priority Class / Processor Affinity

* `PriorityClass`Priority of the process:`Idle`, `BelowNormal`, `Normal`, `AboveNormal`, `High`, `RealTime`.
  In YAML you can write in any register.`High`, `high`. . . By default.`Normal`.
* `ProcessorAffinity`- kernel bitmask:`0xFF`= up to 8 kernels,`0x03`=
  first two,`0x0F`= first four. Format:`0x…`(hex)
  number (if there are letters A-F is treated as hex). Default: 0/not
  All kernels of the system are allowed to process.

If the priority/affinity setting fails (e.g. not enough)
The process starts anyway, the error is ignored.

### Mute

`Mute: true`It drowns out the sound of the running process. After the start in the background is questioned
Windows Audio Session API`AudioMuter`VolMuter based: as soon as the process
An audio session will appear (usually in the first seconds), it will be displayed.`SetMute(true)`.
If the session did not appear (for 10 attempts at 500 ms) – just nothing
The error is not critical.

---

## Service menu

The menu header displays all service parameters, including new ones:`RedirectStdIO`, `LogDays`, `StopWaitMs`, `StopKillTree`, `StopMethod`,
`RestartDelayMs`, `RestartMaxTries`how`unlimited`upon`int.MaxValue`)`EnvFile`line`Processing: PriorityClass/ProcessorAffinity/Mute`line`NetHook: enabled/disabled ...`.

Action:

| Item | Action. |
| --- | --- |
| Start service | launch |
| Stop service. | Stop the service (graceful)`StopMethod`) |
| Restart Service | stop + launch |
| Service State | state |
| Run Console (Current View) | start exe with interception of output to the current console (log is not written) |
| Run Console (New View) | Exe launch in a separate console (without interception) |
| Kill the Running Process | kill exe processes by name |
| Show NetHook Configuration | Show the current NetHook block (read-only) |
| Install Service | set up service on parameters from the config |
| Remove Service | delete the service (after deleting - return to the main menu) |
| Back/Exit | back |

---

## Register

The service to be installed shall receive:

| Meaning. | Description |
| --- | --- |
| `hint` | `dkxce console as service v2 (c) github.com/dkxce 2026`- tagging their services |
| `ServiceAsConsole`(REG SZ) | A pure YAML fragment of this service only (including a block)`NetHook:`) |
| `ImagePath` | supplement`"--serviceName=<SystemName>"` |
| `ErrorControl` | `1` |
| `DelayedAutostart` | `0` |
| `FailureActions` | Binary Array (Recovery + Restart) |
| `type` | `|= InteractiveProcess` |
| Account | Local System, StartType Automatic |

Installation/removal - through`AssemblyInstaller`; service parameters are transmitted
installer through a static field`ServiceInstallerLaucher.CurrentItem`.

---

## Logs.

File name (as in the original project + service name):

```
<папка службы>\logs\<имя-exe>-<serviceName>-YYYYMMDD-log.txt
```

Example:`max_user_bot.exe-MaxBotTuyaNarodmonService-20261205-log.txt`.

* Everyday file, append, UTF-8.
* Prefixed lines`[EXE hh:mm:ss]`.
* Write at start`[EXE ...] ======== STARTED ======== <exe>`right after
  successful launch`[EXE ...] ======== STARTED with PID <pid> ======== <exe>`.
* Storage period: files`*-log.txt`older`LogDays`Removed when opening a new
  log`LogWriter.PruneOldLogs`).
* “Run Console (Current View)” does not create a log file.
* NetHook lines are written with a prefix.`[NETHOOK hh:mm:ss]`(in the same log, if`RedirectStdIO: true`Or stderr.

NetHook Log (DLL itself)`NetHook.Log: true`:

```
<папка хоста>\logs\<имя-exe>-<serviceName>-NetHook-[DATE]-log.txt
```

Here.`[DATE]`replace DLL with`yyyyMMdd`each record (file per day).

Prix`RedirectStdIO: false`No interception, no log file is written (except errors)
start-up in service mode).

---

## Stop the process (StopMethod)

Bitmask (similar to NSSM)`AppStopMethodSkip`:

| Bit | Meaning. | Method |
| --- | --- | --- |
| 1 | `1` | `WM_CLOSE`process windows |
| 2 | `2` | `Ctrl+Break` / `Ctrl+C`process-group |
| 4 | `4` | `TerminateProcess` (`Process.Kill`) |
| 8 | `8` | `taskkill /T /F`(all tree) |

By default.`StopMethod: 15`All methods are applied**orderly**between
stepping`StopWaitMs`(If the process is over, we stop.)

`StopKillTree: true`Adds the final kill-tree fanback, even if bit 8 is not
exposed.

**Features:** `WM_CLOSE`works for GUI applications with windows;`Ctrl+C`/`Break`- for console (Python scripts are usually processed). If the application does not
reacts, the next step (`Terminate`/`KillTree`) will terminate it by force.

---

## Environmental Variables (EnvFile)

`EnvFile`A path to a file with environment variables that are added to
process environment (for all launch paths: service, Current View,
New View.

File format:

```
# комментарий (также ; и пустые строки)
KEY=VALUE
export KEY2=VALUE2
"KEY3"="value with spaces"
```

* Commentary lines`#`/`;`And the empty ones are ignored.
* `export`at the beginning of the line is cut.
* Values in quotation marks`"..."`/`'...'`) removed.

The path will be resolved with respect to:
1. directory of exe-applications;
2. host directory`ConsoleAsService.exe`.

---

## Restart policy

Service mode`ServiceLauncher.Loop`:

1. Starts the process (`RunConsole`), awaiting release (exit code).
2. If the exit code . 0 is the increment of the failure counter; otherwise, the reset is 0.
3. Waiting for the next launch`RestartDelayMs`Ms.
4. If successive failures have been achieved`RestartMaxTries`- writes in the log`Restart limit reached (...); giving up.`And stops service.

`RestartMaxTries = int.MaxValue`(By default) is unlimited.`0`- unlimited.

Prix`RedirectStdIO: false`The process is also in service mode, so
The policy works in both regimes.

---

## NetHook (traffic proxies)

[NetHookok](../NetHook/README.md)DLL intercepts Winsock in the target process
and directing TCP/UDP via proxy (SOCKS5, HTTP CONNECT or HTTP CONNECT over)
TLS. ConsoleAsService integrates it without manually starting the injector.

### How it works.

1. When assembled`BuildCSClass.py`sew`FileStorage.cs`fresh`NetHook64/32.dll` и `NetHook64/32Inject.exe`(gathering)`NetHook\build.cmd`).
2. When starting the process with`NetHook.Enabled: true`:
3. `UniversalExeDetector`The PE header defines the exe
   (x86/x64, AnyCPU, ARM, etc.) and selects the right injector/DLL.
4. process is created in a state**suspended** (`CREATE_SUSPENDED`,
   `SuspendedProcessLauncher`);
5. a suspended process is injected with a DLL configuration from YAML
   (transmitted by arguments to the injector: enabled, log, logdebug, logfallback,
   fallbackdirect, noproxy, rdns, udp, type, tls, insecure, bypass, host, port,
   user, pass, log;
6. The flow of the process resumes - the application starts already under the hooks.
7. Works in all launch modes: service, Run Console (Current View),
   Run Console (New View).

### Block fields`NetHook:`

| Field. | Type | Shut up. | Description |
| --- | --- | --- | --- |
| `Enabled` | bool | `false` | inject NetHook |
| `Log` | bool | `true` | write the NetHook log (in`log=`-Argument, see above) |
| `LogDebug` | bool | `false` | log-in |
| `LogFallback` | bool | `true` | Proxy failure log/fallback |
| `FallbackDirect` | bool | `true` | with an unavailable proxy:`true`- directly,`false`- block |
| `NoProxy` | string | `192.168.0.0/24,10.0.0.0/24,10.0.0.1` | List of addresses/subnets (CIDRs) that go directly |
| `RemoteDns` | bool | `false` | DNS via proxy (fake-IP) |
| `Udp` | bool | `false` | UDP via SOCKS5 UDP ASSOCIATE |
| `ProxyType` | string | `socks5` | `socks5` | `http` | `https` |
| `ProxyTls` | bool | `false` | TLS to proxy (equivalent)`https`) |
| `ProxyTlsInsecure` | bool | `false` | Do not check the proxy certificate |
| `BypassLocal` | bool | `true` | loopback |
| `ProxyHost` | string | `127.0.0.1` | proxy |
| `ProxyPort` | int | `1080` | proxy |
| `ProxyUser` | string | \* | login (SOCKS5/Basic) |
| `ProxyPass` | string | \* | password |
| `Dll` | string | — | optional full path to your NetHookXX.dll |

Prix`Enabled: true`The DLL and injector are selected automatically by
exe architecture; block`NetHook:`You can look at the menu.
?**Show NetHook Configuration**) and check by row in the log`[NETHOOK ...]`.

---

## Frequent questions

**Why is exe not reassembled (MSB3026/MSB3027)?**Launched service holds`ConsoleAsService.exe`. Stop the service.
(services.msc/`sc stop`) or copy the assembly manually from`obj\Release\`.

**Installation of the service drops with "Should I specify value for source"?**In the current version, this is eliminated:`AssemblyInstaller`uses a static field`ServiceInstallerLaucher.CurrentItem`; transfer through`state`It's not working.

**Is the service visible in "Installed Services"?**Check that it is installed with this exe (hint v2). Old project services`MaxBotTuyaNarodmonService`(hint v1) not shown.

**How to stop a script that does not respond to Ctrl+C?**Enlarge.`StopWaitMs`Change the order/composition`StopMethod`Or rely on it.
final`StopKillTree`.

**Is NetHook not injected into a 32-bit process?**Make sure that`UniversalExeDetector`What is the architecture and what is`NetHook32.dll`/`NetHook32Inject.exe`sewn`FileStorage.cs`They're going`NetHook\build.cmd`).

**Where's the NetHook log?**
`logs\<exe>-<serviceName>-NetHook-[DATE]-log.txt`at`NetHook.Log: true`).
Injection statuses - strings`[NETHOOK ...]`in the main log or stderr.