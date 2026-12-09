# Changelog

Formato basado en [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/).
Este proyecto usa versionado `vMAJOR.MINOR.PATCH` con tag git por release.

## [Unreleased]

### Recovery v2.6.0 (`firmware/bootloader`)
- **Toques optimizados**: muestreo a 100 Hz (antes 50 Hz) con debounce de
  2 muestras → respuesta más rápida y sin toques fantasma.
- **Telemetría FPS en vivo**: VSYNC del panel y FPS renderizados, visibles en
  el subtítulo del menú, en Diagnósticos y en el test táctil.
- **Diagnósticos ampliados del ESP32-S3-WROOM-1**: modelo derivado (N16R8),
  revisión del chip, velocidad/modo de Flash, PSRAM y SRAM con bloque mayor,
  expánder/GT911, bus I²C, partición en ejecución, **motivo del último
  reinicio** (power-on, panic, watchdog, brownout, deep sleep…) y versión IDF.
- **Caché de verificación SHA-256**: `hasValidApp()` ya no re-verifica 6 MB en
  cada redibujo del menú/diagnóstico (antes podía ejecutarse 3–4 veces por
  frame); se refresca cada 2 s o al pulsar una acción.
- **Test táctil sin sobrecarga**: solo redibuja el canvas de 768 KB cuando el
  dedo se mueve (antes cada 15 ms).


## [3.1.2] - 2026-12-09

Fases 2–4 de la auditoría completa: robustez, refactor puntual y rendimiento.

### Robustez / correcciones
- **Use-after-free del teclado corregido**: guard `LV_EVENT_DELETE` sobre el
  textarea objetivo en `attachKeyboard()` (antes `lv_obj_clean()` podía liberarlo
  con el teclado vivo → crash/heap corruption al siguiente toque).
- `g_themes` pasa a `inline` en `theme_engine.h`: instancia única compartida
  (antes el override de `/themes/custom.json` nunca llegaba a la UI y se
  duplicaba el estado por unidad de traducción; −1.3 KB de RAM global).
- Escrituras NVS desde Core 1 envueltas en `sys_iso_flash_begin/end`:
  guardado del token API y salto a Recovery (NVS + otadata).
- `BoardHAL::SdLockGuard` (RAII) en los últimos accesos MicroSD sin proteger:
  captura a SD de DevBridge (antes tomaba el mutex a mano) y `SD.exists` del
  fetch del navegador.
- Stack del task radio/storage de Core 0: 6 KB → 8 KB.

### Rendimiento
- **Allocator LVGL híbrido** (`lv_mem_psram.c`): objetos pequeños (≤256 B) en
  SRAM interna con reserva intocable de 160 KB para mbedTLS/DMA; buffers grandes
  en PSRAM octal.
- `UIKit::setLabelIfChanged()`: los widgets de 1 Hz (Home, barra de estado,
  YT Music) ya no invalidan ni realocan cuando el texto no cambió.
- Formateo a buffer de pila en vez de concatenar `String` en ticks de 1 Hz.
- La liberación HID (`sendMediaKey`) ya no bloquea el task de UI 28 ms por
  toque: en Core 1 usa un timer one-shot de LVGL (en Core 0 se mantiene,
  es inocuo).
- Eliminado `delay(350)` del callback de UI al cambiar la frecuencia de pantalla.
- `PERFORMANCE.md`: metodología de medición y experimentos pendientes de
  validación en hardware (PSRAM 120 MHz, pclk 16 MHz con más líneas DMA,
  `-O3`/LTO, segundo draw unit).

## [3.1.1] - 2026-12-09

- Añadidos `LICENSE` (GPL-3.0), `SECURITY.md`, `CONTRIBUTING.md`, workflow CI
  (compilación en push/PR + chequeo de sintaxis), `.gitignore` ampliado y
  README con secciones de licencia/seguridad/contribución.

## [3.1.0] - 2026-12-09

Primera release de la Fase 1 de la auditoría. **Unifica la numeración** de
`firmware/os` (antes v2.7.0) con `firmware/os_c` (antes v3.0.x) en una línea
canónica.

### Seguridad
- **API token por dispositivo** (32 hex, generado en el primer arranque y
  persistido en NVS) obligatorio en todos los endpoints Wi-Fi de
  control/telemetría (`/api/dev`, `/api/lock`, `/api/cmd`, `/api/telemetry`,
  `/api/state`, `/api/replies`, `/api/screenshot.bmp`, `/dev`) vía cabecera
  `X-Metro-Token` o `?token=`. Se lee por USB Serial con `DEV:TOKEN`.
- **Acciones de control ahora son POST** (blindaje CSRF) en `/api/dev`,
  `/api/lock` y `/api/cmd`.
- `/api/notify` y `/api/meta` siguen abiertos para integraciones
  (MacroDroid/Tasker) pero **sanitizan** sus campos.
- **Anti-XSS**: escape de atributos HTML y valores JSON; la página `/ytm` pinta
  respuestas con `textContent` en lugar de `innerHTML`.
- **OTA**: verificación **SHA-256 contra `latest.json`** (OS y Recovery) antes
  de tocar la Flash; imagen rechazada si no coincide. El workflow publica
  `recovery_sha256` y deja de interpolar inputs en el shell (inyección).
- La **contraseña Wi-Fi ya no se escribe** en `/data/config_backup.json`
  (MicroSD); backups antiguos se leen una vez y se reescriben sin ella.

### Robustez
- `BoardHAL::SdLockGuard` (mutex recursivo RAII) en accesos MicroSD de
  `pim_storage`, `os_config`, `theme_engine` y `web_engine`.
- Escrituras NVS de PIM desde Core 1 envueltas en `sys_iso_flash_begin/end`.

### Herramientas
- `dev_ctl.ps1`: `-Token` / `METROSLASH_TOKEN` / `-Action token`, acciones por
  POST y mensaje claro en 401.
- README actualizado (token, endpoints, `firmware/os_c`).

## [2.7.0] - anterior

Full MetroSlashOS UX/UI + Bluetooth + Zero-Glitch 14 MHz/12L DMA (sin `set_pclk`
dinámico, +13 KB SRAM para OTA HTTPS). Ver historial git hasta `v2.7.0`.

## [3.0.1] / [3.0.0] - línea os_c

Línea experimental 100% C puro sobre FreeRTOS + ESP-IDF (`firmware/os_c`).
Queda absorbida en la numeración unificada a partir de v3.1.0.
