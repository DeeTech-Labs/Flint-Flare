[Кадрирование и бинарные форматы SDK](https://github.com/DeeTech-Labs/Flint-IgniteSDK/blob/main/docs/ru/ARCHITECTURE.md) · [Реестр методов и разрешений](https://github.com/DeeTech-Labs/Flint-IgniteSDK/blob/main/docs/ru/REGISTRY.md).

[English translation](../en/COMPANION-PROTOCOL.md)

# Протокол Companion v1

Core, Flare и симулятор используют одинаковые кодеки. SDK формирует реестр методов из [spec/services.json](https://github.com/DeeTech-Labs/Flint-IgniteSDK/blob/main/spec/services.json).

Совместимость проверяется по версии протокола, ревизии контракта разработки, идентификатору сборки и необходимым возможностям. Одной версии 1 недостаточно. Текстового резервного протокола нет.

BLE требует шифрования, аутентификации и привязки. Открыть окно сопряжения и подтвердить числовое сравнение можно только через сохранённый локальный USB-канал. Разрешения устройства и локальная политика Flare независимы; для чувствительных данных нужны оба разрешения.

UUID сервиса, RX и TX: `e7f1000{1,2,3}-7a1e-4b5c-9d2f-46544c494e54`. Подтверждаемые фрагменты GATT по 20 байт переносят те же полные бинарные кадры, что USB.
