# Сборка и проверка Flare

[Оглавление](INDEX.md) · [English](../en/BUILD.md) · [Пользование](USER-GUIDE.md) · [Разработка](DEVELOPMENT.md)

## Инструменты

При включённом `BUILD_TESTING` нужен Qt Test. Тест `timezone_sessions` проверяет смену пояса и сезонные переходы в симуляторе. При запуске `--smoke --capture` файлы с суффиксами `.zone.png` и `.zone-narrow.png` показывают ручной и автоматический режимы.

Git, CMake3.21+, C/C++20, Qt6.5+ с Quick/Quick Controls/Quick Dialogs, SerialPort,
Bluetooth, Widgets, ShaderTools; на Linux также QtDBus. Установите соответствующие
development modules в своём Qt kit. Не смешивайте Qt MinGW с MSVC или разные architectures.
CI настроен на Qt6.10.2/Linux/macOS/Windows; текущие локальные проверки выполнены на
Windows Qt6.12 MinGW15.1. Это не подтверждение физического транспорта на всех ОС.

Python3.11+ и Pillow нужны **до CMake configure**: общий SDK генерирует factory assets
даже без tests. CairoSVG/system Cairo нужны только для SVG conversion. Lua включена в SDK.
Активируйте окружение Qt/compiler и Python перед запуском Studio: он ищет Python в PATH.

## Сборка из текущего checkout

Из корня Flare, после `git status`/`git submodule status`:

```sh
git submodule update --init --recursive
python -m pip install Pillow
cmake -S . -B build/docs-flare -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH=/path/to/Qt/kit
cmake --build build/docs-flare --config Debug --parallel 2
ctest --test-dir build/docs-flare -C Debug --output-on-failure
```

Замените `/path/to/Qt/kit` реальным kit, либо опустите prefix при system Qt. В Windows
Developer PowerShell/MSVC executable — `build/docs-flare/Debug/flint_flare.exe`. Для Windows Ninja/MinGW — `build/docs-flare/flint_flare.exe`, Linux — `build/docs-flare/flint_flare`, macOS single-config — `build/docs-flare/flint_flare.app/Contents/MacOS/flint_flare`. Для Ninja добавьте `-G Ninja`
при первом configure. Не меняйте generator/compiler в существующем build.
Успех — запуск окна и `100% tests passed`, а не только скомпилированный executable.

Используйте версию SDK, закреплённую в `platform/` (контракт `0x20261115`, FLM3).
Если CMake запомнил путь к другому SDK, задайте `-DFLINT_PLATFORM_DIR=<путь к Flare>/platform`.
При подключении по Companion Flare проверяет и идентификатор устройства. Обновляйте
Flare и прошивку вместе, чтобы обе сборки использовали профиль `flint_spark`.

Generated registries/factory/examples находятся в build/.../platform/generated, source
snapshots не используются вместо генерации. Старые root manifest fields не поддерживаются.

### Сравнение заводских пакетов Spark

При настройке CMake эта ревизия SDK создаёт 14 пакетов, включая `calendar.ignit` («События»). Flare встраивает их в `:/factory`. Для сравнения с независимой сборкой OS закрепите одну ревизию SDK в обоих проектах. Выполните из корня Flare следующую команду, заменив `../flint_os/build/events` на каталог сборки прошивки.

```sh
python platform/tools/compare_factory.py ../flint_os/build/events/generated/sdk/factory build/docs-flare/platform/generated/factory
```

Ожидаемый результат — `matched=14 errors=0`. Скрипт проверяет целостность, имена и побайтовое совпадение пакетов. Тест `preview_hub` проверяет, какие заводские экраны можно открыть из Ignite Hub. Жесты и настройки проверяет `preview_navigation`, а снимки диагностики — `preview_diagnostics`. Для трёх приложений есть отдельные тесты `preview_world_clock`, `preview_device_info` и `preview_notes`. Тест `preview_application_api` проверяет ввод, смену поколения и передачу кадров. Тест `preview_metrics` проверяет время обработки кадров и подсчёт пикселей на компьютере. У каждого сценария свой лимит в 15 секунд. Запустить все тесты Preview можно командой `ctest --test-dir build -R '^preview_' --output-on-failure`.

## Проверка Bluetooth и интерфейса Flare в Linux

При `BUILD_TESTING=ON` нужны `dbus-daemon`, Qt Test и доступ к `/dev/ptmx` для псевдотерминала. Для отдельной проверки без часов
и адаптера запустите из корня проекта

```sh
cmake --build build/docs-flare --target bluez_discovery_tests bluez_ui_tests --parallel 1
ctest --test-dir build/docs-flare -R '^bluez_(discovery|pairing|gatt|ui|ui_animated)$' --parallel 1 --output-on-failure
```

Каждый тест запускает собственную шину D-Bus. Тестовый сервис задерживает ответы,
возвращает ошибки и меняет порядок завершения запросов. Он проверяет выбор
устройства, отмену, быстрый повторный поиск, отключение и освобождение
сеанса. Тест сопряжения проверяет подтверждение кода, отправителя и устройство,
отказ и обработку запоздалых ответов.
Тест GATT проверяет задержки при подключении и поиске сервисов, подписку
на индикации, запись с подтверждением, отмену и быстрое переподключение.

`bluez_ui_animated` запускает окно Flare с анимациями, а `bluez_ui` повторяет
тот же сценарий с выключенными анимациями. Оба теста используют программную
отрисовку Qt Quick и изолированные настройки. Qt Test нажимает кнопку подключения
сразу после появления окна. В выводе `ctest -V` отдельно видны загрузка окна,
длительность кликов, первый кадр, завершение перехода и максимальная пауза
между событиями таймера UI. Перед нажатием кнопки поиска тест проверяет положение
страницы в выведенном кадре. Порог 1,5 с служит для обнаружения зависаний под
нагрузкой и не задаёт целевую частоту кадров.

Тест задерживает обновление списка портов и ответы BlueZ, проверяя таймер
интерфейса и вывод кадров. В списке портов есть только псевдотерминал.
Запросы `hello` и `info` проходят через Core закреплённого SDK. Эффекты GPU,
радиоканал, реальный USB и совместимость с часами требуют отдельной проверки.

### Проверка GPU в Linux

Для этой проверки нужен локальный экран X11 или XWayland, аппаратное ускорение
Mesa GLX и плагин Qt offscreen с поддержкой GLX. По умолчанию тест отключён.

```sh
cmake -S . -B build/docs-flare -DBUILD_TESTING=ON -DFLINT_BLUEZ_GPU_TEST=ON
cmake --build build/docs-flare --target bluez_ui_tests --parallel 1
ctest --test-dir build/docs-flare -R '^bluez_ui_gpu$' --parallel 1 -V
```

Qt Quick использует OpenGL без вывода окна на рабочий стол. Тест проверяет
активный контекст отрисовки через `GLX_MESA_query_renderer`. Если ускорение
не подтверждено, в том числе при выборе llvmpipe, тест завершается ошибкой.
Во время задержки поиска тест проверяет ход анимации шейдера на главной
странице, затем открывает страницы часов и Hub и проверяет загрузку содержимого.
Bluetooth по-прежнему использует изолированную шину D-Bus.

Для интервалов таймера UI от 80 мс в журнал попадают последнее действие,
длительность интервала, процессорное время потока UI и число принудительных
переключений контекста. Последнее действие помогает найти участок для анализа.
Интервал включает задержки планировщика, отрисовку и работу теста. По нему
нельзя определить длительность вызова Bluetooth или задержку физического экрана.

## Offline и UI-проверки

При включённых тестах нужен Qt Quick Test. Тест `usb_port_picker` проверяет
обновление списка, сохранение выбора, исчезновение и замену USB-порта без
обращения к устройствам. Соберите цель `usb_port_tests` и запустите
`ctest -R '^usb_port_picker$'` из каталога сборки.

Проверки переходят к следующему шагу по сигналам симулятора и после отрисовки кадра. `desktop_offline` проверяет семь страниц на ширине 1320 и 540 пикселей, а после переподключения сверяет смещение и подтверждение UTC. Общий срок сценария составляет 15 секунд, для `background_service_ui` — 20 секунд, включая сохранение снимков. При тайм-ауте смотрите номер этапа `phase`. Во время обхода экранов `page` от 1 до 7 относится к широкому окну, от 8 до 14 — к узкому. Поле `zoneStep` показывает шаг проверки часового пояса.

CTest desktop_offline запускает настоящее QML приложение с временным Simulator, без
подключения USB/BLE и без перечисления портов. Для отдельных проверок на Linux
запустите `companion_tests --simulator-only` и `preview_input_tests --simulator-only`
из каталога сборки. Этот режим пропускает сценарии с псевдотерминалом и проверку
недоступности Bluetooth. Обычный CTest сохраняет полный набор.
Для ручного smoke/capture задайте `QT_QPA_PLATFORM=offscreen` и
`QT_QUICK_BACKEND=software` (в PowerShell `$env:ИМЯ='значение'`), затем:

```sh
build/docs-flare/flint_flare --smoke --capture build/docs-flare/flare.png
```

Для Visual Studio добавьте Debug/ и .exe в путь; для macOS используйте bundle executable, указанный выше. Создаются дополнительные `.watch.png`,
`.watch-narrow.png`, `.overview.png`, `.overview-narrow.png` и другие состояния рядом с PNG.
background_service_ui устанавливает реальный thermometer-service в simulator и сохраняет
wide RU/narrow EN capture. Это не mock layout с нарисованными строками и не physical test.
`ctest -N` перечисляет targets; `-R background_service` выбирает service controller/UI.
SDK tests включены при BUILD_TESTING; FLINT_ENABLE_LUA влияет на Lua tests.

## Compiler и Preview

Studio вызывает общий compile_ignite.py из SDK resources отдельным Python subprocess.
Для CLI: `python platform/tools/compile_ignite.py platform/examples/counter/project.json
build/docs-flare/counter.ignit`. Проверяйте пакет также ignite-check из SDK build.
Simulator исполняет тот же Core по nextWake, хранит private data в session temp directory,
не выдумывает физическую батарею и помечает sensor samples simulation. Закрытие/новый
simulator session не является проверкой durable reboot физической Flash.
Remote Preview показывает scene устройства, без второй копии его Lua. Локальный Preview
передаёт координаты мыши и касаний, клавиши и колесо в текущем поколении Runtime. Предпросмотр часов доступен только для чтения.
[API/examples](https://github.com/DeeTech-Labs/Flint-IgniteSDK/blob/main/docs/ru/APP-QUICKSTART.md).

Build/test/temp artifacts только в owning build/ и temp/. Для отдельно собираемого SDK
submodule используйте platform/build/. [Матрица проверок](DEVELOPMENT.md).
