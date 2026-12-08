# ConsoleAsService

[RU](README.md) | [EN](README.en.md)   
[EXTENDED VERSION 1.2.0. 0](https://github.com/dkxce/ConsoleAsService/tree/main/ConsoleAsService)

Windows Wrapping Service (.NET Framework 4.8.1, C#)`MaxBotTuyaNarodmonService`managed through YAML configuration and
fixative**few**different services from one exe.

> Detailed documentation (with examples of YAML, StopMethod, EnvFile, policy)
> restart, NetHook-proxing - in[ConsoleAsService/README. md](ConsoleAsService/README.md).

One ex.`ConsoleAsService.exe`It can simultaneously:

* be a "control console" (run manually)`Environment.UserInteractive`);
* be any of the installed services: when Windows starts at the command line
  transmitted`--serviceName=<SystemName>`The service is read from the registry and
  The appropriate exe is launched with arguments.

## Composition of the project

```
ConsoleAsService/
├── ConsoleAsService.csproj    # TargetFramework v4.8.1, WinExe, OutputPath ..\python\dist\,
│                              # PreBuildEvent -> ..\..\NetHook\build.cmd
├── Program.cs                 # точка входа, ConsoleHelper, ConsoleMenu, ServiceLauncher,
│                              # ServiceManager (реестр/службы/процессы), LogWriter,
│                              # инсталлеры, меню, NetHook-интеграция
├── SvcConfig.cs               # модель YAML ConsoleAsService: v1, YamlConfigReader,
│                              # NetHookOptions
├── AudioMuter.cs              # заглушение аудио процесса (ISimpleAudioVolume)
├── UniversalExeDetector.cs    # определение разрядности/типа exe по PE-заголовку
├── SuspendedProcessLauncher.cs# запуск процесса с CREATE_SUSPENDED (CreateProcess + pipes)
├── FileStorage.cs             # СГЕНЕРИРОВАН: вшитые бинарники NetHook (Base64-ресурсы)
├── App.config
├── app.manifest               # asInvoker
├── Properties/AssemblyInfo.cs
└── README.md / README.png     # полная документация
```

`FileStorage.cs`scripted`NetHook\BuildCSClass\BuildCSClass.py`When assembling a C# project (sewed fresh)`NetHook64/32.dll`and both injectors.

Going in`python\dist\ConsoleAsService.exe`(Like the rest of the project).

## YAML format

Configuration files are normal`.yml`in the current folder. The file is considered valid:

* the first empty line - the title`ConsoleAsService: v1`;
* Next at zero indentation - service keys`<Ключ>:`for example`Service001:`);
* service parameters - with a gap of 2;
* block`NetHook:`- with indentation 2, its parameters - with indentation 4.

Service fields (`ServiceItem`) - in addition to the basic, there is additional management:

| Field. | Description | Example |
| --- | --- | --- |
| `ConfigName` | config | `Main` |
| `SystemName` | Windows service name | `MaxBotTuyaNarodmonService` |
| `DisplayName` | map-name | `MaxBotTuyaNarodmon Service` |
| `Description` | description | `dkxce Max Bot (max_user_bot Tuya) Narodmon Sender` |
| `Executable` | Exe to run (path or name in the service folder) | `max_user_bot.exe` |
| `Arguments` | exe | `--serviceName=bobic` |
| `LogDays` | storage period | `7` |
| `RedirectStdIO` | intercept stdout/stderr (log) | `true` |
| `StopWaitMs` | pause between stop steps, MS | `5000` |
| `StopKillTree` | final kill-tree foulback | `true` |
| `StopMethod` | batmask | `15` |
| `RestartDelayMs` | pause before restart, ms. | `1000` |
| `RestartMaxTries` | launch-limit | `2147483647` |
| `EnvFile` | environment-file | `env.txt` |
| `PriorityClass` | priority of the process`Idle`..`RealTime`) | `Normal` |
| `ProcessorAffinity` | kernel bitmask (`0xFF`= up to 8 kernels | `0`(all nuclei) |
| `Mute` | silence the audio of the running process | `false` |
| `NetHook` | NetHook proxy block (see README) | `Enabled: true …` |

Full table, YAML example and block documentation`NetHook:`- See.[ConsoleAsService/README. md](ConsoleAsService/README.md).

If valid`.yml`Not in the current folder - when you start it is created`default_config.yml`with default values (real service from the original)
draft:

```
ConsoleAsService: v1
max_user_bot:
  ConfigName: max_user_bot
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
  EnvFile: ''
  PriorityClass: Normal
  ProcessorAffinity: 0x0
  Mute: false
```

(in real life)`default_config.yml`Then there's another block.`NetHook:`- See.`ConsoleAsService\SvcConfig.cs`).

## Launch modes

### 1. Console (UserInteractive)

When manually run, the program:

1. Initializes the console (`ConsoleHelper.InitializeConsole`).
2. Scans the current folder on`*.yml`valid-headed`ConsoleAsService: v1`and prints found (if there are no files, create)`default_config.yml`).
3. Shows the main menu:
4. **File settings**- list of found`.yml`point
   Load settings from file (selection dialogue)`.yml`file via console menu
   on**folder and disk navigation**: `[..]`- up,`[drive] X:\`- CDs,`[dir]`- subfolders,`[yml]`- files. After selecting the file, the list opens.
   service (if the service is one - immediately its menu).
5. **Installed services**List of services installed by this utility
   down`hint` = `dkxce console as service v2 (c) github.com/dkxce 2026`);
   points are displayed in format`<DisplayName> (<SystemName>)`(without description)
   when choosing a service, its config is read from the registry (`ServiceAsConsole`).
6. All sub-menu have points.`Back`(back) and`Exit`(Exit from the program);
   On the main menu,`Exit`.
7. A service menu is opened for the selected service (see below).

### 2. Windows mode of service

The service is established with an argument in`ImagePath`:

```
"C:\...\ConsoleAsService.exe" "--serviceName=bobic"
```

At start of service (`!Environment.UserInteractive` и `--serviceName=<SystemName>`:

1. Reading from the registry.`HKLM\SYSTEM\CurrentControlSet\Services\<SystemName>`significance`ServiceAsConsole`- pure YAML fragment (header + just this one)
   service).
2. Parsit him in`ServiceItem`.
3. Launch.`ServiceLauncher(item)` — `ServiceBase`restart
   ?`RunConsole`waiting for the completion of the executor → repeat.
4. The output of the bot is intercepted and written to the log (see “Logs”).

## Start the process and NetHook

* Prix`RedirectStdIO: true`process`CreateProcess`piped
  (Stdout/stderr intercept).
* Prix`NetHook.Enabled: true` — **suspended-launch**: the process is created with`CREATE_SUSPENDED`, `UniversalExeDetector`determines the exe level, in
  the suspended process is injected with the desired NetHook DLL (config from the block)`NetHook:`), then resume flow.
* After the start, apply`PriorityClass`, `ProcessorAffinity`, `Mute`(Audio jamming through`AudioMuter`) in all modes.

## Clicks on the service menu

In the menu of a particular service, all parameters are displayed in the "cap" (SystemName,
ConfigName, DisplayName, Description, Executable, Arguments, Logging, Stop,
Restart, Processing, EnvFile, NetHook and actions are available:

* Start Service - install the service by parameters from the config
* Start Service / Stop Service / Restart Service / Service State
* Run Console (Current View) – Exe launch with interception of output to the current console
  ?`RunConsole(item, true)`, no log created )
* Run Console (New View) – Launch exe in a separate console`RunConsoled`)
* Kill Running Process – Kill Exe Processes
* Show NetHook Configuration – Show the current NetHook block (read-only)
* Install Service – Install Service
* Remove Service – Remove Service
* Back - back
* Exit - Exit from the program

There is no “scan” item (listing all installed services) inside the service menu.
It is listed on the main menu as “Installed Services”. Paragraphs of change
There are no service options in the service menu (options are set in YAML).

## Register

The service to be installed shall receive:

* `hint` = `dkxce console as service v2 (c) github.com/dkxce 2026`- Mark,
  the utility finds its services (the old project uses hint v1),
  Therefore, the services of the old project are not shown in the new list;
* `ServiceAsConsole`(REG SZ) – A pure YAML fragment for this service only
  (heading)`ConsoleAsService: v1`+ one service;
* `ImagePath`supplement`"--serviceName=<SystemName>"`;
* as in the source:`ErrorControl=1`, `DelayedAutostart=0`, `FailureActions`,
  `type |= InteractiveProcess`, Local System, Automatic.

## Logs.

Rule (as in the original design + service name to distinguish between multiple services)
with one exe:

```
<папка службы>\logs\<имя-exe>-<serviceName>-YYYYMMDD-log.txt
```

For example,`max_user_bot.exe-MaxBotTuyaNarodmonService-20261205-log.txt`
(`LogFileName(exe, serviceName)`= lower case name exe +`-`+ serviceName +`-`+ date + + date +`-log.txt`).

* File.**daily**, append.
* Prefixed lines`[EXE hh:mm:ss]`When the bot starts,`[EXE ...] ======== STARTED ======== <exe>`; after launch --`STARTED with PID <pid>`; at completion,`STOPPED with PID <pid> (exit code N)`.
* The flow of the log is static, closes when the day changes and in`OnStop`.
* Storage period:`*-log.txt`older**`LogDays`**Days (from YAML) are removed when
  opening a new file (`LogWriter.PruneOldLogs(logDir, logDays)`if`LogDays`Not set/<=0 - takes 7 days.
* “Run Console (Current View)” – only the console, the log file is not created.
* NetHook Statuses - Lines`[NETHOOK hh:mm:ss]`(in the same log at`RedirectStdIO: true`Or stderr.

Log of the DLL NetHook itself (at`NetHook.Log: true`:

```
<папка хоста>\logs\<имя-exe>-<serviceName>-NetHook-[DATE]-log.txt
```

`[DATE]`replace DLL with`yyyyMMdd`each record (file per day).

## Where what's stored

| What? | Where |
| --- | --- |
| Service configurations (YAML) | `*.yml`Next to Exe (in the current folder) |
| Defult config. | `default_config.yml`(created if)`.yml`no |
| Established service configure | `HKLM\SYSTEM\CurrentControlSet\Services\<SystemName>\ServiceAsConsole` |
| Label your services | `...\Services\<SystemName>\hint` = `dkxce console as service v2 ...` |
| Logs of running bots | `<папка службы>\logs\<имя-exe>-<serviceName>-ГГГГММДД-log.txt`storage`LogDays`days |
| Log NetHook DLL | `<папка хоста>\logs\<имя-exe>-<serviceName>-NetHook-[DATE]-log.txt` |
| NetHook sewn binaries | `FileStorage.cs`(Base64 resources); in temp:`ConsoleAsService-5144d47f09b7-v64.exe/.dll` |

## Notes

* Installation/deletion of services requires administrator rights (manifesto)`asInvoker`.
  as in the source.
* `AssemblyInstaller`receiver`ServiceItem`statically`ServiceInstallerLaucher.CurrentItem` в
  `ServiceManager.Install` / `ServiceManager.Uninstall`(installer)`ServiceInstallerLaucher.Install/Uninstall`It takes ServiceName.
  DisplayName/Description.
* The new project uses**hint**(v2) does not see the service,
  established`MaxBotTuyaNarodmonService`(hint v1) - optional.
* MSBuild from Visual Studio 2022 with .NET Framework 4.8.1 and
  C++ workload: PreBuildEvent collects NetHook`NetHook\build.cmd`then`BuildCSClass.py`generate`FileStorage.cs`with sewn DLL/injectors.