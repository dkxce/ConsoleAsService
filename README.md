# ConsoleAsService

[RU](README.md) | [EN](README.en.md)         

Windows-служба-обёртка (.NET Framework 4.8.1, C#) — «консоль как служба»: один
`ConsoleAsService.exe` умеет управлять несколькими Windows-службами, запускающими
произвольные консольные приложения (боты, скрипты, агенты) с перехватом вывода,
логированием, автоперезапуском и graceful-остановкой.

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
7. [Меню службы](#меню-службы)
8. [Реестр](#реестр)
9. [Логи](#логи)
10. [Остановка процесса (StopMethod)](#остановка-процесса-stopmethod)
11. [Переменные окружения (EnvFile)](#переменные-окружения-envfile)
12. [Политика перезапуска](#политика-перезапуска)
13. [Частые вопросы](#частые-вопросы)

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

---

## Структура проекта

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

Сборка кладёт exe в `python\dist\ConsoleAsService.exe` (общий каталог exe проекта).

---

## Сборка

Требуется Visual Studio 2022 (или Build Tools) с рабочим .NET Framework 4.8.1 SDK.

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
- параметры сервиса — с отступом 2 пробела.

### Поля сервиса

| Поле | Тип | По умолч. | Описание |
|---|---|---|---|
| `ConfigName` | string | — | имя/псевдоним конфига |
| `SystemName` | string | — | системное имя службы Windows |
| `DisplayName` | string | — | отображаемое имя службы |
| `Decription` | string | — | описание службы (опечатка сохранена; читается и `Description`) |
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

### Пример

```yaml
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
4. Для выбранного сервиса открывается меню службы.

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

## Меню службы

В шапке меню выводятся все параметры службы, включая новые:
`RedirectStdIO`, `StopWaitMs`, `StopKillTree`, `StopMethod`,
`RestartDelayMs`, `RestartMaxTries` (как `unlimited` при `int.MaxValue`),
`EnvFile`.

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
| Install Service | установить службу по параметрам из конфига |
| Remove Service | удалить службу (после удаления — возврат в главное меню) |
| Back / Exit | назад / выход |

---

## Реестр

Устанавливаемая служба получает:

| Значение | Описание |
|---|---|
| `hint` | `dkxce console as service v2 (c) github.com/dkxce 2026` — метка своих служб |
| `ServiceAsConsole` (REG_SZ) | чистый YAML-фрагмент только этой службы |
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

## Скриншот программы

<img src="README.png"/>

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