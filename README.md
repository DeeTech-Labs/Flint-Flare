<p align="center">
  <img src=".github/assets/readme-hero.svg" width="960" alt="Иллюстрация: серебристый знак Flare, окно предпросмотра Ignite и часы FlinT Spark">
</p>

<h1 align="center">Flint Flare</h1>

<p align="center"><strong>Настольное приложение для FlinT Spark: подключите часы, настройте их и проверьте приложения Ignite.</strong></p>

<p align="center"><sub>Иллюстрация симулятора и FlinT Spark. Это не скриншот приложения.</sub></p>

<p align="center">
  <a href="https://github.com/DeeTech-Labs/Flint-Flare/actions/workflows/desktop-tests.yml"><img src="https://github.com/DeeTech-Labs/Flint-Flare/actions/workflows/desktop-tests.yml/badge.svg?branch=main" height="28" alt="Статус сборки и тестов Flint Flare в ветке main"></a>
  <a href="#текущий-статус"><img src=".github/assets/readme/badge-platforms.svg" width="198" height="28" alt="Целевые платформы: Windows, Linux и macOS"></a>
  <a href="#без-часов"><img src=".github/assets/readme/badge-simulator.svg" width="148" height="28" alt="Локальный симулятор без часов"></a>
  <a href="docs/ru/INDEX.md"><img src=".github/assets/readme/badge-docs.svg" width="98" height="28" alt="Русская документация Flare"></a>
  <a href="LICENSE"><img src=".github/assets/readme/badge-license.svg" width="125" height="28" alt="Лицензия PolyForm Noncommercial 1.0.0"></a>
</p>

<p align="center">
  <a href="#без-часов"><img src=".github/assets/readme/entry-simulator.svg" width="380" alt="Без часов: попробовать локальный симулятор"></a>
  <a href="#подключение-устройства"><img src=".github/assets/readme/entry-spark.svg" width="380" alt="С FlinT Spark: подключение по USB или Bluetooth LE"></a>
</p>

<p align="center">
  <a href="#быстрый-старт">Быстрый старт</a> ·
  <a href="#сборка-из-исходников">Сборка</a> ·
  <a href="#документация">Документация</a> ·
  <a href="#лицензия">Лицензия</a> ·
  <a href="#участники">Участники</a> ·
  <a href="docs/en/README.md">English</a>
</p>

## Возможности

- **Подключить часы.** Выберите USB-порт или Bluetooth LE, просмотрите сведения об устройстве и синхронизируйте время.
- **Управлять Ignite.** Устанавливайте пакеты `.ignit`, запускайте компоненты, выбирайте циферблат, тему и язык. В Ignite Hub можно просмотреть, выдать и отозвать разрешения.
- **Собрать и проверить своё приложение.** Блок Ignite Studio в Ignite Hub собирает локальный проект в `.ignit`. Запустите Ignite без платы в локальном симуляторе и откройте «Обзор → Экран часов».
- **Проверить фоновые службы.** В диагностике можно увидеть их состояние и управлять ими на совместимом устройстве или в симуляторе.

## Быстрый старт

Готовых установщиков пока нет: [соберите Flare из исходников](#сборка-из-исходников). Страница публикаций: [GitHub Releases](https://github.com/DeeTech-Labs/Flint-Flare/releases).

### Без часов

После запуска в разделе подключения нажмите **Запустить симулятор**. Откройте **Обзор → Экран часов** или попробуйте установить `.ignit` в Ignite Hub. При остановке симулятора его временное хранилище удаляется.
### С FlinT Spark

Подключите FlinT Spark кабелем USB с передачей данных и выберите порт. Если хотите использовать Bluetooth, начните сопряжение по инструкции ниже.

### Сборка из исходников

Подготовьте Git, CMake 3.21+, компилятор C++20, Python 3.11+ с Pillow и Qt 6.5+ с модулями Quick, Quick Controls, Quick Dialogs, Serial Port, Bluetooth, Widgets и Shader Tools (на Linux также DBus). Для сборки с тестами в Linux установите `dbus-daemon` и Qt Test. Используйте Qt, собранную для вашего компилятора и архитектуры. Если Qt не системная, передайте при конфигурации `-DCMAKE_PREFIX_PATH=/путь/к/комплекту/Qt`. Если CMake находит другой Python, явно укажите `-DPython3_EXECUTABLE=/путь/к/python` с установленным Pillow.

```sh
git clone --recurse-submodules https://github.com/DeeTech-Labs/Flint-Flare.git
cd Flint-Flare
cmake -S . -B build/readme -DCMAKE_BUILD_TYPE=Debug
cmake --build build/readme --config Debug --parallel 2
ctest --test-dir build/readme -C Debug -R '^desktop_offline$' --output-on-failure
```

| Комплект | Файл запуска |
| --- | --- |
| Windows · Visual Studio | `build/readme/Debug/flint_flare.exe` |
| Windows · Ninja или MinGW | `build/readme/flint_flare.exe` |
| Linux | `build/readme/flint_flare` |
| macOS · одноконфигурационный генератор | `build/readme/flint_flare.app/Contents/MacOS/flint_flare` |

`desktop_offline` запускает настоящий интерфейс Qt Quick с временным симулятором, без поиска или подключения USB/Bluetooth-устройств. Для уже клонированного проекта выполните `git submodule update --init --recursive`. [Инструкция по сборке и полному набору тестов](docs/ru/BUILD.md).

## Подключение устройства

1. В разделе подключения выберите USB или Bluetooth LE. Flare не подключается к устройству автоматически.
2. При первой BLE-привязке оставьте USB подключённым: откройте окно сопряжения, выберите устройство Bluetooth и подтвердите совпадающий код по доверенному USB-каналу.
   Если Bluetooth выключен, включите его на Spark в «Настройки → Bluetooth» или во Flare по USB.
3. Дождитесь проверки совместимости. В Ignite Hub можно управлять приложениями, а в обзоре — синхронизировать часы.

Передача данных CPU/RAM требует и разрешения активного Ignite с нужной областью, и локального согласия в Flare. [Пошаговая инструкция по подключению и разрешениям](docs/ru/USER-GUIDE.md).

## Текущий статус

Flare находится в разработке. Первое поддерживаемое устройство — **FlinT Spark** с совместимой сборкой [FlinT OS](https://github.com/DeeTech-Labs/FlinT-OS). CI собирает и тестирует настольное приложение на Windows, Linux и macOS; это не подтверждает работу физического USB/Bluetooth на всех конфигурациях. Flare не прошивает устройства и не содержит удалённого магазина Ignite. Для прошивки используются инструменты FlinT OS и ESP-IDF.

## Устройство проекта

`src/platform_app/` — логика приложения, `src/device/` — Bluetooth и BlueZ, `qml/` — интерфейс Qt Quick. Иконки, шрифты и эффекты находятся в `assets/`, `brand/` и `shaders/`; переводы — в `translations/`.

`platform/` — закреплённый подмодуль [Flint IgniteSDK](https://github.com/DeeTech-Labs/Flint-IgniteSDK). Из него Flare получает общий Core, Runtime, форматы и компилятор пакетов.

## Документация

- **Пользователям:** [руководство](docs/ru/USER-GUIDE.md) · [сборка и проверка](docs/ru/BUILD.md) · [оглавление](docs/ru/INDEX.md).
- **Разработчикам:** [разработка Flare](docs/ru/DEVELOPMENT.md) · [архитектура](docs/ru/ARCHITECTURE.md) · [протокол Companion](docs/ru/COMPANION-PROTOCOL.md) · [локализация](docs/ru/LOCALIZATION.md).
- **Проект:** [логотип и иконки](docs/ru/BRANDING.md) · [история изменений](CHANGELOG.md) · [сайт экосистемы](https://flint.deetech.ru/) · [DeeTech Labs](https://github.com/DeeTech-Labs).
- **Обратная связь:** [вклад в проект](CONTRIBUTING.md) · [поддержка](SUPPORT.md) · [безопасность](SECURITY.md) · [правила сообщества](CODE_OF_CONDUCT.md) · [обсуждения на GitHub](https://github.com/DeeTech-Labs/Flint-Flare/discussions).

## Лицензия

Flint Flare распространяется по [PolyForm Noncommercial 1.0.0](LICENSE). Для разработки бесплатных и платных независимых Ignite действует [отдельное разрешение](docs/ru/SDK-DEVELOPMENT-PERMISSION.md), включая необходимые средства Studio и Preview. См. [условия лицензирования](docs/ru/LICENSING.md) и [уведомления о компонентах](NOTICE).

## Участники

Спасибо всем, кто пишет код, проверяет сборки, находит ошибки и улучшает переводы. [Участники на GitHub](https://github.com/DeeTech-Labs/Flint-Flare/graphs/contributors).
