# ConsoleAsService

[RU](README.md) | [EN](README.en.md)          
[EXTENDED VERSION 1.2.0.0](https://github.com/dkxce/ConsoleAsService/tree/main/ConsoleAsService)         

Windows-служба-обёртка (.NET Framework 4.8.1, C#) — развитие идеи
`MaxBotTuyaNarodmonService`, но управляемая через YAML-конфигурации и
устанавливающая **несколько** разных служб из одного exe.

> Подробная документация (с примерами YAML, StopMethod, EnvFile, политикой
> перезапуска, NetHook-проксированием) — в
> [ConsoleAsService/README.md](ConsoleAsService/README.md).

Один exe `ConsoleAsService.exe` умеет одновременно:

- быть «консолью управления» (запущен вручную, `Environment.UserInteractive`);
- быть любой из установленных служб: при старте службой Windows в командную строку
  передаётся `--serviceName=<SystemName>`, конфиг службы читается из реестра и
  запускается соответствующий exe с аргументами.

## Состав проекта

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

`FileStorage.cs` генерируется скриптом `NetHook\BuildCSClass\BuildCSClass.py`
при сборке C#-проекта (вшивает свежие `NetHook64/32.dll` и оба инжектора).

Собирается в `python\dist\ConsoleAsService.exe` (как и остальные exe проекта).

## Формат YAML

Файлы конфигурации — обычные `.yml` в текущей папке. Валидным считается файл:

- первая непустая строка — заголовок `ConsoleAsService: v1`;
- далее на нулевом отступе — ключи сервисов `<Ключ>:` (например `Service001:`);
- параметры сервиса — с отступом 2 пробела;
- блок `NetHook:` — с отступом 2, его параметры — с отступом 4.

Поля сервиса (`ServiceItem`) — помимо базовых, есть доп. управление:

| Поле | Описание | Пример |
|---|---|---|
| `ConfigName` | имя/псевдоним конфига | `Main` |
| `SystemName` | системное имя службы Windows | `MaxBotTuyaNarodmonService` |
| `DisplayName` | отображаемое имя | `MaxBotTuyaNarodmon Service` |
| `Description` | описание службы | `dkxce Max Bot (max_user_bot Tuya) Narodmon Sender` |
| `Executable` | exe для запуска (путь или имя в папке службы) | `max_user_bot.exe` |
| `Arguments` | аргументы exe | `--serviceName=bobic` |
| `LogDays` | срок хранения логов, дней | `7` |
| `RedirectStdIO` | перехватывать stdout/stderr (лог) | `true` |
| `StopWaitMs` | пауза между шагами остановки, мс | `5000` |
| `StopKillTree` | финальный kill-tree фолбэк | `true` |
| `StopMethod` | битовая маска методов остановки | `15` |
| `RestartDelayMs` | пауза перед перезапуском, мс | `1000` |
| `RestartMaxTries` | лимит неудачных запусков | `2147483647` |
| `EnvFile` | файл переменных окружения | `env.txt` |
| `PriorityClass` | приоритет процесса (`Idle`..`RealTime`) | `Normal` |
| `ProcessorAffinity` | битовая маска ядер (`0xFF` = до 8 ядер) | `0` (все ядра) |
| `Mute` | заглушить аудио запускаемого процесса | `false` |
| `NetHook` | блок прокси NetHook (см. README) | `Enabled: true …` |

Полная таблица, пример YAML и документация блока `NetHook:` — см.
[ConsoleAsService/README.md](ConsoleAsService/README.md).

Если валидных `.yml` в текущей папке нет — при запуске создаётся
`default_config.yml` с дефолтными значениями (реальный сервис из исходного
проекта):

```yaml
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

(в реальном `default_config.yml` после этого идёт ещё блок `NetHook:` — см.
`ConsoleAsService\SvcConfig.cs`).

## Режимы запуска

### 1. Консольный (UserInteractive)

При запуске вручную программа:

1. Инициализирует консоль (`ConsoleHelper.InitializeConsole`).
2. Сканирует текущую папку на `*.yml` с валидным заголовком `ConsoleAsService: v1`
   и печатает найденные (если файлов нет — создаёт `default_config.yml`).
3. Показывает главное меню:
   - **File settings** — список найденных `.yml` + пункт
     «Load settings from file» (диалог выбора `.yml` файла через консольное меню
     с **навигацией по папкам и дискам**: `[..]` — вверх, `[drive] X:\` — диски,
     `[dir]` — подпапки, `[yml]` — файлы). После выбора файла открывается список
     его сервисов (если сервис один — сразу его меню).
   - **Installed services** — список служб, установленных этой утилитой
     (по `hint` = `dkxce console as service v2 (c) github.com/dkxce 2026`);
     пункты выводятся в формате `<DisplayName> (<SystemName>)` (без описания);
     при выборе службы её конфиг читается из реестра (`ServiceAsConsole`).
   - Во всех под-меню есть пункты `Back` (назад) и `Exit` (выход из программы);
     в главном меню — `Exit`.
4. Для выбранного сервиса открывается меню службы (см. ниже).

### 2. Режим службы Windows

Служба устанавливается с аргументом в `ImagePath`:

```
"C:\...\ConsoleAsService.exe" "--serviceName=bobic"
```

При старте службой (`!Environment.UserInteractive` и `--serviceName=<SystemName>`):

1. Читает из реестра `HKLM\SYSTEM\CurrentControlSet\Services\<SystemName>`
   значение `ServiceAsConsole` — чистый YAML-фрагмент (заголовок + только этот
   сервис).
2. Парсит его в `ServiceItem`.
3. Запускает `ServiceLauncher(item)` — `ServiceBase` с циклом перезапуска
   (`RunConsole` → ждёт завершения экзешника → повтор).
4. Вывод бота перехватывается и пишется в лог (см. «Логи»).

## Запуск процесса и NetHook

- При `RedirectStdIO: true` процесс запускается через `CreateProcess` с pipes
  (перехват stdout/stderr).
- При `NetHook.Enabled: true` — **suspended-запуск**: процесс создаётся с
  `CREATE_SUSPENDED`, `UniversalExeDetector` определяет разрядность exe, в
  приостановленный процесс инжектируется нужная NetHook DLL (конфиг из блока
  `NetHook:`), затем поток возобновляется.
- После старта применяются `PriorityClass`, `ProcessorAffinity`, `Mute`
  (заглушение аудио через `AudioMuter`) во всех режимах.

## Клики меню службы

В меню конкретного сервиса выводятся все параметры в «шапке» (SystemName,
ConfigName, DisplayName, Description, Executable, Arguments, Logging, Stop,
Restart, Processing, EnvFile, NetHook) и доступны действия:

- Start Service — установить службу по параметрам из конфига
- Start Service / Stop Service / Restart Service / Service State
- Run Console (Current View) — запуск exe с перехватом вывода в текущую консоль
  (`RunConsole(item, true)`, лог не создаётся)
- Run Console (New View) — запуск exe в отдельной консоли (`RunConsoled`)
- Kill Running Process — убить процессы exe
- Show NetHook Configuration — показать текущий блок NetHook (read-only)
- Install Service — установить службу
- Remove Service — удалить службу
- Back — вернуться
- Exit — выйти из программы

Пункта «скан» (перечисления всех установленных служб) внутри меню службы нет —
он вынесен в главное меню как «Installed services». Пунктов изменения
параметров службы в меню службы тоже нет (параметры задаются в YAML).

## Реестр

Устанавливаемая служба получает:

- `hint` = `dkxce console as service v2 (c) github.com/dkxce 2026` — метка,
  по которой утилита находит свои службы (старый проект использует hint v1,
  поэтому службы старого проекта в новом списке не показываются);
- `ServiceAsConsole` (REG_SZ) — чистый YAML-фрагмент только для этой службы
  (заголовок `ConsoleAsService: v1` + один сервис);
- `ImagePath` дополняется `"--serviceName=<SystemName>"`;
- как в исходнике: `ErrorControl=1`, `DelayedAutostart=0`, `FailureActions`,
  `type |= InteractiveProcess`, LocalSystem, Automatic.

## Логи

Правило (как в исходном проекте + имя службы, чтобы различать несколько сервисов
с одним exe):

```
<папка службы>\logs\<имя-exe>-<serviceName>-YYYYMMDD-log.txt
```

Например `max_user_bot.exe-MaxBotTuyaNarodmonService-20261205-log.txt`
(`LogFileName(exe, serviceName)` = имя exe в нижнем регистре + `-` + serviceName +
`-` + дата + `-log.txt`).

- Файл **на каждый день**, append.
- Строки с префиксом `[EXE hh:mm:ss]`, при старте бота —
  `[EXE ...] ======== STARTED ======== <exe>`; после запуска —
  `STARTED with PID <pid>`; при завершении — `STOPPED with PID <pid> (exit code N)`.
- Поток лога статический, закрывается при смене дня и в `OnStop`.
- Срок хранения: `*-log.txt` старше **`LogDays`** дней (из YAML) удаляются при
  открытии нового файла (`LogWriter.PruneOldLogs(logDir, logDays)`); если
  `LogDays` не задан/<=0 — берётся 7 дней.
- Пункт «Run Console (Current View)» — только консоль, лог-файл не создаётся.
- Статусы NetHook — строки `[NETHOOK hh:mm:ss]` (в тот же лог при
  `RedirectStdIO: true`, иначе в stderr).

Лог самой DLL NetHook (при `NetHook.Log: true`):

```
<папка хоста>\logs\<имя-exe>-<serviceName>-NetHook-[DATE]-log.txt
```

`[DATE]` заменяется DLL на `yyyyMMdd` при каждой записи (файл на день).

## Где что хранится

| Что | Где |
|---|---|
| Конфигурации служб (YAML) | `*.yml` рядом с exe (в текущей папке) |
| Дефолтный конфиг | `default_config.yml` (создаётся, если `.yml` нет) |
| Конфиг установленной службы | `HKLM\SYSTEM\CurrentControlSet\Services\<SystemName>\ServiceAsConsole` |
| Метка своих служб | `...\Services\<SystemName>\hint` = `dkxce console as service v2 ...` |
| Логи запущенных ботов | `<папка службы>\logs\<имя-exe>-<serviceName>-ГГГГММДД-log.txt`, хранение `LogDays` дней |
| Лог NetHook DLL | `<папка хоста>\logs\<имя-exe>-<serviceName>-NetHook-[DATE]-log.txt` |
| Вшитые бинарники NetHook | `FileStorage.cs` (Base64-ресурсы); в temp: `ConsoleAsService-5144d47f09b7-v64.exe/.dll` |

## Примечания

- Установка/удаление служб требует прав администратора (манифест `asInvoker`,
  как в исходнике).
- `AssemblyInstaller` получает `ServiceItem` через статическое поле
  `ServiceInstallerLaucher.CurrentItem` в
  `ServiceManager.Install` / `ServiceManager.Uninstall` (инсталлер
  `ServiceInstallerLaucher.Install/Uninstall` берёт оттуда ServiceName/
  DisplayName/Description).
- Новый проект использует **другой hint** (v2), поэтому не видит службы,
  установленные старым `MaxBotTuyaNarodmonService` (hint v1) — по выбору.
- Для сборки нужен MSBuild из Visual Studio 2022 с .NET Framework 4.8.1 и
  C++ workload: PreBuildEvent собирает NetHook (`NetHook\build.cmd`), затем
  `BuildCSClass.py` генерирует `FileStorage.cs` с вшитыми DLL/инжекторами.