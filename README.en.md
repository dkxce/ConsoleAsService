# ConsoleAsService

[RU](README.md) | [EN](README.en.md)

Windows Wrapping Service (.NET Framework 4.8.1, C#) – Console as a Service`ConsoleAsService.exe`Can manage multiple Windows services running
arbitrary console applications (bots, scripts, agents) with output interception,
Logging, autorestart and graceful stop.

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
7. [Service menu](#меню-службы)
8. [Register](#реестр)
9. [Logs.](#логи)
10. [Stop the process (StopMethod)](#остановка-процесса-stopmethod)
11. [Environmental Variables (EnvFile)](#переменные-окружения-envfile)
12. [Restart policy](#политика-перезапуска)
13. [Frequent questions](#частые-вопросы)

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

---

## Structure of the project

```
ConsoleAsService/
├── ConsoleAsService.csproj    # .NET Framework 4.8.1, WinExe, OutputPath ..\python\dist\
├── Program.cs                 # точка входа, ConsoleHelper, StopSignals, ConsoleMenu,
│                              # ServiceLauncher, ServiceManager (реестр/службы/процессы),
│                              # LogWriter, инсталлеры, меню
├── SvcConfig.cs               # модель YAML ConsoleAsService: v1, YamlConfigReader
├── App.config
├── app.manifest               # asInvoker
├── Properties/AssemblyInfo.cs
└── README.md
```

Assembly puts exe in`python\dist\ConsoleAsService.exe`(general exe catalogue of the project).

---

## Assembly

Visual Studio 2022 (or Build Tools) with a working .NET Framework 4.8.1 SDK is required.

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
* Service parameters - with a gap of 2.

### Service fields

| Field. | Type | Shut up. | Description |
| --- | --- | --- | --- |
| `ConfigName` | string | — | config |
| `SystemName` | string | — | Windows service name |
| `DisplayName` | string | — | servicename |
| `Decription` | string | — | description of the service (typo saved; read and`Description`) |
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

### Example

```
ConsoleAsService: v1
max_user_bot:
  ConfigName: Main
  SystemName: MaxBotTuyaNarodmonService
  DisplayName: MaxBotTuyaNarodmon Service
  Decription: dkxce Max Bot (max_user_bot Tuya) Narodmon Sender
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
7. A service menu is opened for the selected service.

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

## Service menu

The menu header displays all service parameters, including new ones:`RedirectStdIO`, `StopWaitMs`, `StopKillTree`, `StopMethod`,
`RestartDelayMs`, `RestartMaxTries`how`unlimited`upon`int.MaxValue`)`EnvFile`.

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
| Install Service | set up service on parameters from the config |
| Remove Service | delete the service (after deleting - return to the main menu) |
| Back/Exit | back |

---

## Register

The service to be installed shall receive:

| Meaning. | Description |
| --- | --- |
| `hint` | `dkxce console as service v2 (c) github.com/dkxce 2026`- tagging their services |
| `ServiceAsConsole`(REG SZ) | A pure YAML fragment of this service |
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

## Screenshot of the program

<img src="README.png"/>

---

## Frequent questions

**Why is exe not reassembled (MSB3026/MSB3027)?**Launched service holds`ConsoleAsService.exe`. Stop the service.
(services.msc/`sc stop`) or copy the assembly manually from`obj\Release\`.

**Installation of the service drops with "Should I specify value for source"?**In the current version, this is eliminated:`AssemblyInstaller`uses a static field`ServiceInstallerLaucher.CurrentItem`; transfer through`state`It's not working.

**Is the service visible in "Installed Services"?**Check that it is installed with this exe (hint v2). Old project services`MaxBotTuyaNarodmonService`(hint v1) not shown.

**How to stop a script that does not respond to Ctrl+C?**Enlarge.`StopWaitMs`Change the order/composition`StopMethod`Or rely on it.
final`StopKillTree`.