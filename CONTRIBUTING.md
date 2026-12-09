# Contribuyendo a MetroSlashOS

¡Gracias por tu interés! Este es un proyecto de firmware embebido (ESP32-S3, FreeRTOS, LVGL 9) donde **cada cambio debe compilar limpio** antes de mezclarse.

## Flujo de trabajo

1. **Baja y rama** desde `main`:
   ```powershell
   git checkout -b feat/mi-cambio
   ```
2. **Compila siempre** antes de enviar (ambos targets si tocas código compartido):
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\scripts\build.ps1 -Target os
   powershell -ExecutionPolicy Bypass -File .\scripts\build.ps1 -Target all
   ```
   La compilación debe terminar `=== COMPILACIÓN COMPLETADA SIN ERRORES ===`.
3. **Commits canónicos**: el historial usa el formato `vX.Y.Z: <resumen>` para releases y mensajes descriptivos en inglés/español para trabajo intermedio. No reescribas historia ya publicada.
4. **PRs**: describe *qué* y *por qué*, incluye el resultado del build y, si aplica, captura de pantalla del UI.

## Reglas del código

- **Nombres en español** para UI/strings visibles; identificadores en inglés.
- **Sin `delay()` en callbacks de UI/LVGL** (bloquea el task de Core 1). Usa `lv_refr_now(nullptr)` para pintar una vez o timers de LVGL.
- **Textos de widgets 1 Hz** deben usar `UIKit::setLabelIfChanged()` (evita invalidación + realloc por segundo).
- **Acceso a MicroSD** solo con `BoardHAL::SdLockGuard` (mutex recursivo compartido con la task de hot-plug en Core 0).
- **Escrituras NVS desde Core 1** envueltas en `sys_iso_flash_begin()/sys_iso_flash_end()`.
- **Entradas HTTP/BLE no confiables** pasan por `sanitizeField()`; la salida a HTML/JSON se escapa (`htmlAttrEsc`, `jsonEsc`).
- **Endpoints nuevos de control**: método **POST** + `DevBridge::requireToken()`.
- **No subas artefactos**: `.bin`, `.elf`, `.tools/`, capturas (ver `.gitignore`).

## Estructura

- `firmware/os/` — SO productivo (C++/LVGL). Es donde va la mayoría de los cambios.
- `firmware/os_c/` — variante experimental 100% C (0% LVGL).
- `firmware/bootloader/` — Recovery táctil (partición `factory`).
- `libs/Waveshare7HAL/` — HAL de hardware (pantalla RGB, GT911, SD, I²C).
- `scripts/` — toolchain PowerShell autocontenida en `.tools/`.

## Licencia

Al contribuir aceptas que tu aporte se licencie bajo **GPL-3.0** (ver `LICENSE`).
