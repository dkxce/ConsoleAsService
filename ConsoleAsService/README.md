# ConsoleAsService

[RU](README.md) | [EN](README.en.md)          

Windows-служба-обёртка (.NET Framework 4.8.1, C#) — «консоль как служба»: один
`ConsoleAsService.exe` умеет управлять несколькими Windows-службами, запускающими
произвольные консольные приложения (боты, скрипты, агенты) с перехватом вывода,
логированием, автоперезапуском, graceful-остановкой, приоритетом/ядрами,
заглушением звука и опциональным проксированием через **NetHook**.

Службы настраиваются YAML-файлами, несколько служб из одного exe, конфигурация
установленной службы хранится в реестре.

---

## Содержание

1. [Возможности](#возможности)
2. [Структура проекта](#структура-проекта)
3. [Сборка](#сборка)
4. [Быстрый старт](#быстрый-старт)
5. [Формат YAML-конфигурации](#формат-yaml-конфигурации)
6. [Режимы запуска](#режимы-запуска)
7. [Запуск, приоритет, ядра, Mute](#запуск-приоритет-ядра-mute)
8. [Меню службы](#меню-службы)
9. [Реестр](#реестр)
10. [Логи](#логи)
11. [Остановка процесса (StopMethod)](#остановка-процесса-stopmethod)
12. [Переменные окружения (EnvFile)](#переменные-окружения-envfile)
13. [Политика перезапуска](#политика-перезапуска)
14. [NetHook (проксирование трафика)](#nethook-проксирование-трафика)
15. [Частые вопросы](#частые-вопросы)

---

## Возможности

- Один exe = **менеджер** (интерактивное консольное меню) и **службы** (режим
  `--serviceName=<SystemName>`).
- Несколько служб из одного exe, у каждой — свой YAML и реестровый конфиг.
- Запуск любого exe/скрипта с аргументами.
- Перехват stdout/stderr и запись в лог-файл (`RedirectStdIO`).
- Автоперезапуск при падении с задержкой (`RestartDelayMs`) и лимитом попыток
  (`RestartMaxTries`).
- Graceful-остановка по битовой маске методов (`StopMethod`): WM_CLOSE →
  Ctrl+Break/C → Terminate → KillTree.
- Переменные окружения из файла (`EnvFile`).
- Консольный режим без лог-файла (`Run Console (Current View/New View)`).
- Ротация логов по дням, автоочистка старых (`LogDays`).
- Просмотр состояния службы (start/stop/restart/state).
- Приоритет процесса (`PriorityClass`) и привязка к ядрам (`ProcessorAffinity`).
- Заглушение звука процесса (`Mute`) через Windows Audio Session API.
- **NetHook** — опциональное проксирование TCP/UDP произвольного exe через
  SOCKS5/HTTP/HTTPS-прокси (инъекция в приостановленный процесс при старте).

---

## Структура проекта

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

`FileStorage.cs` генерируется скриптом `NetHook\BuildCSClass\BuildCSClass.py`
(при сборке C#-проекта) и вшивает свежие артефакты NetHook.

Сборка кладёт exe в `python\dist\ConsoleAsService.exe` (общий каталог exe проекта).

---

## Сборка

Требуется Visual Studio 2022 (или Build Tools) с рабочим .NET Framework 4.8.1 SDK
и workload «C++» (для сборки NetHook). При сборке C#-проекта автоматически
запускается `NetHook\build.cmd` (PreBuildEvent) — он собирает NetHook DLL и
инжекторы для x64 и Win32, после чего `BuildCSClass.py` генерирует `FileStorage.cs`
с вшитыми бинарниками, и компилируется сам `ConsoleAsService.exe`.

```
"C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe" \
  ConsoleAsService\ConsoleAsService.csproj /p:Configuration=Release /t:Build /v:minimal /nologo
```

Результат: `python\dist\ConsoleAsService.exe`.

> Если exe занят запущенной службой, копирование не удастся (MSB3026/MSB3027):
> остановите службу перед сборкой, либо скопируйте вручную из
> `ConsoleAsService\obj\Release\`.

---

## Быстрый старт

1. Соберите проект (см. выше).
2. Запустите `ConsoleAsService.exe` вручную (лучше от администратора, если будете
   устанавливать службы).
3. Если рядом нет `.yml` с заголовком `ConsoleAsService: v1`, программа создаст
   `default_config.yml` с дефолтным сервисом.
4. Отредактируйте YAML под свой exe (см. [формат](#формат-yaml-конфигурации)).
5. В главном меню: **File settings** → выберите файл → выберите сервис →
   **Install Service**.
6. Затем **Start Service**. Вывод приложения пишется в `logs\` (см.
   [Логи](#логи)).

---

## Формат YAML-конфигурации

Валидный YAML:

- первая непустая строка — заголовок `ConsoleAsService: v1`;
- далее на нулевом отступе — ключи сервисов `<Ключ>:` (например `Service001:`);
- параметры сервиса — с отступом 2 пробела;
- блок `NetHook:` — с отступом 2, его параметры — с отступом 4.

### Поля сервиса

| Поле | Тип | По умолч. | Описание |
|---|---|---|---|
| `ConfigName` | string | — | имя/псевдоним конфига |
| `SystemName` | string | — | системное имя службы Windows |
| `DisplayName` | string | — | отображаемое имя службы |
| `Description` | string | — | описание службы |
| `Executable` | string | — | exe для запуска (путь или имя в папке службы/хоста) |
| `Arguments` | string | — | аргументы командной строки для exe |
| `LogDays` | int | `7` | срок хранения логов, дней (0/отсутствие → 7) |
| `RedirectStdIO` | bool | `true` | перехватывать stdout/stderr и писать в лог |
| `StopWaitMs` | int | `5000` | сколько ждать выхода процесса после шага остановки |
| `StopKillTree` | bool | `true` | финальный фолбэк — убивать дерево процессов |
| `StopMethod` | int | `15` | битовая маска методов остановки (см. ниже) |
| `RestartDelayMs` | int | `1000` | пауза между перезапусками, мс |
| `RestartMaxTries` | int | `int.MaxValue` | лимит последовательных неудачных запусков (0/безлимит) |
| `EnvFile` | string | — | файл с переменными окружения (см. ниже) |
| `PriorityClass` | string | `Normal` | приоритет процесса: `Idle`, `BelowNormal`, `Normal`, `AboveNormal`, `High`, `RealTime` |
| `ProcessorAffinity` | hex/dec | `0` (все ядра) | битовая маска ядер, напр. `0xFF` (до 8 ядер), `0x03` (первые два); `0`/не задано = все ядра системы |
| `Mute` | bool | `false` | заглушить аудио запускаемого процесса |
| `NetHook` | блок | — | параметры прокси NetHook (см. [раздел](#nethook-проксирование-трафика)) |

### Пример

```yaml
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

При отсутствии `.yml` создаётся `default_config.yml` с этими же полями (сервис
`MaxBotTuyaNarodmonService`).

---

## Режимы запуска

### 1. Консольный (UserInteractive)

При запуске вручную:

1. Инициализируется консоль (UTF-8).
2. Сканируются `*.yml` в текущей папке с валидным заголовком; если нет ни одного —
   создаётся `default_config.yml`.
3. Главное меню:
   - **File settings** — список `.yml` + «Load settings from file» (выбор файла с
     навигацией по папкам/дискам: `[..]`, `[drive] X:\`, `[dir]`, `[yml]`).
   - **Installed services** — службы, установленные утилитой (по `hint` v2),
     формат `<DisplayName> (<SystemName>)`.
   - Везде есть `Back` и `Exit`.
4. Для выбранного сервиса открывается меню службы. Если в выбранном YAML ровно
   один сервис — его меню открывается сразу.

### 2. Режим службы Windows

Установленная служба имеет `ImagePath` вида:

```
"C:\...\ConsoleAsService.exe" "--serviceName=<SystemName>"
```

При старте службой:

1. Читается реестровое значение `ServiceAsConsole` у службы — чистый
   YAML-фрагмент.
2. Парсится в `ServiceItem`.
3. Запускается `ServiceLauncher` — цикл: `RunConsole` → ожидание выхода →
   политика перезапуска.

---

## Запуск, приоритет, ядра, Mute

### Как запускается процесс

При `RedirectStdIO: true` процесс запускается через `CreateProcess` с перенаправлением
stdout/stderr в pipes. При `NetHook.Enabled: true` используется **suspended-запуск**:
процесс создаётся с `CREATE_SUSPENDED`, до возобновления потока в него инжектируется
NetHook, и только потом поток запускается (см. [NetHook](#nethook-проксирование-трафика)).

При `RedirectStdIO: false` процесс запускается обычным способом; в режиме службы
он всё равно дожидается (через `Process.WaitForExit`), поэтому политика перезапуска
работает в обоих режимах.

После старта процесса применяются `PriorityClass`, `ProcessorAffinity` и `Mute`
(функция `ApplyProcessCaps`), во всех режимах запуска.

### PriorityClass / ProcessorAffinity

- `PriorityClass` — приоритет процесса:
  `Idle`, `BelowNormal`, `Normal`, `AboveNormal`, `High`, `RealTime`.
  В YAML можно писать в любом регистре (`High`, `high`, ...). По умолчанию
  `Normal`.
- `ProcessorAffinity` — битовая маска ядер: `0xFF` = до 8 ядер, `0x03` =
  первые два, `0x0F` = первые четыре. Формат: `0x…` (hex) или десятичное
  число (при наличии букв A–F трактуется как hex). По умолчанию (0/не
  задано) процессу разрешены все ядра системы.

Если установка приоритета/affinity не удалась (например, недостаточно
прав) — процесс всё равно запускается, ошибка игнорируется.

### Mute

`Mute: true` заглушает звук запущенного процесса. После старта в фоне опрашивается
Windows Audio Session API (`AudioMuter` на основе VolMuter): как только у процесса
появится аудио-сессия (обычно в первые секунды), ей выставляется `SetMute(true)`.
Если сессия так и не появилась (за 10 попыток по 500 мс) — просто ничего не
заглушается, ошибка не критична.

---

## Меню службы

В шапке меню выводятся все параметры службы, включая новые:
`RedirectStdIO`, `LogDays`, `StopWaitMs`, `StopKillTree`, `StopMethod`,
`RestartDelayMs`, `RestartMaxTries` (как `unlimited` при `int.MaxValue`),
`EnvFile`, строка `Processing: PriorityClass/ProcessorAffinity/Mute` и строка
`NetHook: enabled/disabled ...`.

Действия:

| Пункт | Действие |
|---|---|
| Start Service | запустить службу |
| Stop Service | остановить службу (graceful по `StopMethod`) |
| Restart Service | остановить + запустить |
| Service State | показать состояние |
| Run Console (Current View) | запуск exe с перехватом вывода в текущую консоль (лог не пишется) |
| Run Console (New View) | запуск exe в отдельной консоли (без перехвата) |
| Kill Running Process | убить процессы exe по имени |
| Show NetHook Configuration | показать текущий блок NetHook (read-only) |
| Install Service | установить службу по параметрам из конфига |
| Remove Service | удалить службу (после удаления — возврат в главное меню) |
| Back / Exit | назад / выход |

---

## Реестр

Устанавливаемая служба получает:

| Значение | Описание |
|---|---|
| `hint` | `dkxce console as service v2 (c) github.com/dkxce 2026` — метка своих служб |
| `ServiceAsConsole` (REG_SZ) | чистый YAML-фрагмент только этой службы (включая блок `NetHook:`) |
| `ImagePath` | дополняется `"--serviceName=<SystemName>"` |
| `ErrorControl` | `1` |
| `DelayedAutostart` | `0` |
| `FailureActions` | бинарный массив (восстановление + рестарт) |
| `type` | `|= InteractiveProcess` |
| Account | LocalSystem, StartType Automatic |

Установка/удаление — через `AssemblyInstaller`; параметры службы передаются
инсталлеру через статическое поле `ServiceInstallerLaucher.CurrentItem`.

---

## Логи

Имя файла (как в исходном проекте + имя службы):

```
<папка службы>\logs\<имя-exe>-<serviceName>-YYYYMMDD-log.txt
```

Пример: `max_user_bot.exe-MaxBotTuyaNarodmonService-20261205-log.txt`.

- Файл на каждый день, append, UTF-8.
- Строки с префиксом `[EXE hh:mm:ss]`.
- При старте пишется `[EXE ...] ======== STARTED ======== <exe>`, сразу после
  успешного запуска — `[EXE ...] ======== STARTED with PID <pid> ======== <exe>`.
- Срок хранения: файлы `*-log.txt` старше `LogDays` удаляются при открытии нового
  лога (`LogWriter.PruneOldLogs`).
- Пункт «Run Console (Current View)» лог-файл НЕ создаёт.
- Строки NetHook пишутся с префиксом `[NETHOOK hh:mm:ss]` (в тот же лог, если
  `RedirectStdIO: true`, иначе в stderr).

Лог NetHook (сама DLL) при `NetHook.Log: true`:

```
<папка хоста>\logs\<имя-exe>-<serviceName>-NetHook-[DATE]-log.txt
```

Здесь `[DATE]` заменяется DLL на `yyyyMMdd` при каждой записи (файл на день).

При `RedirectStdIO: false` перехвата нет, лог-файл не пишется (кроме ошибок
запуска в режиме службы).

---

## Остановка процесса (StopMethod)

Битовая маска (аналог NSSM `AppStopMethodSkip`):

| Бит | Значение | Метод |
|---|---|---|
| 1 | `1` | `WM_CLOSE` окнам процесса |
| 2 | `2` | `Ctrl+Break` / `Ctrl+C` в консольную группу процесса |
| 4 | `4` | `TerminateProcess` (`Process.Kill`) |
| 8 | `8` | `taskkill /T /F` (всё дерево) |

По умолчанию `StopMethod: 15` — все методы применяются **по порядку**, между
шагами ожидание `StopWaitMs` (если процесс завершился — останавливаемся).

`StopKillTree: true` добавляет финальный фолбэк kill-tree, даже если бит 8 не
выставлен.

**Особенности:** `WM_CLOSE` работает для GUI-приложений с окнами; `Ctrl+C`/`Break`
— для консольных (Python-скрипты обычно обрабатывают). Если приложение не
реагирует, следующий шаг (`Terminate`/`KillTree`) завершит его принудительно.

---

## Переменные окружения (EnvFile)

`EnvFile` — путь к файлу с переменными окружения, которые добавляются к
окружению запускаемого процесса (для всех путей запуска: служба, Current View,
New View).

Формат файла:

```
# комментарий (также ; и пустые строки)
KEY=VALUE
export KEY2=VALUE2
"KEY3"="value with spaces"
```

- Строки-комментарии `#`/`;` и пустые игнорируются.
- `export ` в начале строки срезается.
- Значения в кавычках (`"..."`/`'...'`) снимаются.

Путь резолвится относительно:
1. каталога exe-приложения;
2. каталога хоста `ConsoleAsService.exe`.

---

## Политика перезапуска

В режиме службы `ServiceLauncher.Loop`:

1. Запускает процесс (`RunConsole`), дожидается выхода (exit code).
2. Если exit code ≠ 0 — инкремент счётчика неудач; иначе сброс в 0.
3. Перед следующим запуском ждёт `RestartDelayMs` мс.
4. Если последовательных неудач достигло `RestartMaxTries` — пишет в лог
   `Restart limit reached (...); giving up.` и останавливает службу.

`RestartMaxTries = int.MaxValue` (по умолчанию) — безлимит; `0` — безлимит.

При `RedirectStdIO: false` процесс тоже дожидается в режиме службы, поэтому
политика работает в обоих режимах.

---

## NetHook (проксирование трафика)

[NetHook](../NetHook/README.md) — DLL, перехватывающая Winsock в целевом процессе
и направляющая TCP/UDP через прокси (SOCKS5, HTTP CONNECT или HTTP CONNECT over
TLS). ConsoleAsService интегрирует её без ручного запуска инжектора.

### Как это работает

1. При сборке `BuildCSClass.py` вшивает в `FileStorage.cs` свежие
   `NetHook64/32.dll` и `NetHook64/32Inject.exe` (собираются `NetHook\build.cmd`).
2. При запуске процесса с `NetHook.Enabled: true`:
   - `UniversalExeDetector` по PE-заголовку определяет разрядность exe
     (x86/x64, AnyCPU, ARM и т.д.) и выбирает нужный инжектор/DLL;
   - процесс создаётся в состоянии **suspended** (`CREATE_SUSPENDED`,
     `SuspendedProcessLauncher`);
   - в приостановленный процесс инжектируется DLL с конфигурацией из YAML
     (передаётся аргументами инжектору: enabled, log, logdebug, logfallback,
     fallbackdirect, noproxy, rdns, udp, type, tls, insecure, bypass, host, port,
     user, pass, log);
   - поток процесса возобновляется — приложение стартует уже под хуками.
3. Работает во всех режимах запуска: служба, Run Console (Current View),
   Run Console (New View).

### Поля блока `NetHook:`

| Поле | Тип | По умолч. | Описание |
|---|---|---|---|
| `Enabled` | bool | `false` | включать инъекцию NetHook |
| `Log` | bool | `true` | писать лог NetHook (в `log=`-аргумент, см. выше) |
| `LogDebug` | bool | `false` | подробный лог DLL |
| `LogFallback` | bool | `true` | лог отказов прокси/fallback |
| `FallbackDirect` | bool | `true` | при недоступном прокси: `true` — напрямую, `false` — блокировать |
| `NoProxy` | string | `192.168.0.0/24,10.0.0.0/24,10.0.0.1` | список адресов/подсетей (CIDR), идущих напрямую |
| `RemoteDns` | bool | `false` | DNS через прокси (fake-IP) |
| `Udp` | bool | `false` | проксировать UDP через SOCKS5 UDP ASSOCIATE |
| `ProxyType` | string | `socks5` | `socks5` \| `http` \| `https` |
| `ProxyTls` | bool | `false` | TLS до прокси (эквивалент `https`) |
| `ProxyTlsInsecure` | bool | `false` | не проверять сертификат прокси |
| `BypassLocal` | bool | `true` | не проксировать loopback |
| `ProxyHost` | string | `127.0.0.1` | адрес прокси |
| `ProxyPort` | int | `1080` | порт прокси |
| `ProxyUser` | string | `` | логин (SOCKS5 / Basic) |
| `ProxyPass` | string | `` | пароль |
| `Dll` | string | — | необязательный полный путь к своей NetHookXX.dll |

При `Enabled: true` разрядность DLL и инжектора подбирается автоматически по
архитектуре запускаемого exe; блок `NetHook:` можно посмотреть в меню
(**Show NetHook Configuration**) и проверить в логе по строкам `[NETHOOK ...]`.

---

## Частые вопросы

**Почему exe не пересобирается (MSB3026/MSB3027)?**
Запущенная служба держит `ConsoleAsService.exe`. Остановите службу
(services.msc / `sc stop`) или скопируйте сборку вручную из `obj\Release\`.

**Установка службы падает с «Необходимо указать значение для source»?**
В текущей версии это устранено: `AssemblyInstaller` использует статическое поле
`ServiceInstallerLaucher.CurrentItem`; передача через `state` не работает.

**Служба не видна в «Installed services»?**
Проверьте, что она установлена этим exe (hint v2). Службы старого проекта
`MaxBotTuyaNarodmonService` (hint v1) не показываются.

**Как остановить скрипт, который не реагирует на Ctrl+C?**
Увеличьте `StopWaitMs`, измените порядок/состав `StopMethod`, либо полагайтесь
на финальный `StopKillTree`.

**NetHook не инжектится в 32-битный процесс?**
Убедитесь, что `UniversalExeDetector` определяет архитектуру верно и что
`NetHook32.dll`/`NetHook32Inject.exe` вшиты в `FileStorage.cs` (они собираются
`NetHook\build.cmd`).

**Где лог NetHook?**
`logs\<exe>-<serviceName>-NetHook-[DATE]-log.txt` (при `NetHook.Log: true`).
Статусы инъекции — строки `[NETHOOK ...]` в основном логе или stderr.