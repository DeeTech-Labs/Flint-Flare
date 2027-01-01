[SDK framing and binary formats](https://github.com/DeeTech-Labs/Flint-IgniteSDK/blob/main/docs/en/ARCHITECTURE.md) · [Method and permission registry](https://github.com/DeeTech-Labs/Flint-IgniteSDK/blob/main/docs/en/REGISTRY.md).

[Русский оригинал](../ru/COMPANION-PROTOCOL.md)

# Companion protocol v1

Core, Flare and the simulator use the same codecs. The SDK generates the method registry from [spec/services.json](https://github.com/DeeTech-Labs/Flint-IgniteSDK/blob/main/spec/services.json).

Flare rejects peers with a different development contract revision, missing build identity or insufficient capabilities even when they report protocol 1. There is no textual command fallback.

BLE requires an authenticated encrypted bond. Opening or confirming pairing is restricted to the retained local USB channel. Watch-side grants and Flare's local data policy are independent; both must permit a sensitive data flow.
