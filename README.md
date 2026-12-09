# MetroSlashOS

Sistema operativo gráfico modular de alto rendimiento para **Waveshare ESP32-S3-Touch-LCD-7** (800×480 RGB565, táctil capacitivo GT911, expansor I²C CH422G/CH32V003, 16 MB Flash, 8 MB Octal PSRAM a 80 MHz, MicroSD con Hot-Plug), fusionando la claridad tipográfica de **NothingOS** (`Doto`, `Space Grotesk`, `Space Mono`) con el lenguaje visual y modular de **Metro UI**.

> **Repositorio oficial:** `https://github.com/bm0x/MetroSlashOS`  
> **Última versión:** `v3.1.2` *(Fases 1–4 de la auditoría: API token + POST en el puente HTTP, verificación SHA-256 OTA, sin contraseña Wi-Fi en backups MicroSD, mutex SD global, heap LVGL híbrido, widgets 1 Hz sin invalidación, fix UAF del teclado)* + `Recovery v2.6` *(Blindaje Anti-Brick en C: Watchdog hardware, Safe-Mode 30 Hz, Rollback A/B automático con SHA-256, Recovery OTA atómico en PSRAM, respaldo automático de Wi-Fi en MicroSD, diagnóstico ampliado del chipset con FPS en vivo)*

---

## Características Principales

### Motor Gráfico de Bajo Nivel en C (39.5 FPS reales sin *tearing*)
- **Doble Framebuffer Hardware + VSYNC (`rgb_antitear.c`)**: LVGL 9.2.2 en `LV_DISPLAY_RENDER_MODE_DIRECT` con heap de widgets alojado en Octal PSRAM (`lv_mem_psram.c`) sobre dos framebuffers completos (`fb0`/`fb1`) y *bounce buffers* DMA de 10 líneas en SRAM interna a 12 MHz (~670 µs de margen anti-glitch con -25% de carga en PSRAM y ~85 KB de SRAM libre para HTTPS), volcado parcial de caché D-Cache (`esp_cache_msync`) solo sobre filas sucias y sincronización de doble semáforo en interrupción `IRAM_ATTR` de `VSYNC`.
- **Compositor de Transiciones 100% en C (`rgb_transition.c`)**: captura la pantalla saliente y entrante en PSRAM y compone transiciones fluidas bloqueadas a VSYNC sin sobrecarga de LVGL (`Push` lateral con paralaje, `Pop` hacia la derecha, subida a Inicio y cortina vertical del Centro de Acciones).
- **Compilación optimizada en `-O2`** con ciclo de vida estricto de aplicación única (`IApp`): al abrir una app, la anterior se destruye por completo para dedicar CPU y RAM únicamente a la tarea activa.

### Navegación, Gestos y Pantalla de Bloqueo
- **4 Gestos de Borde estilo smartphone**:
  - **Borde superior → abajo**: despliega el Centro de Acciones y Notificaciones.
  - **Centro de Acciones → arriba**: cierra el panel.
  - **Borde izquierdo → derecha**: volver atrás (retrocede en navegador, cierra modales o vuelve a la pantalla anterior).
  - **Borde inferior → arriba** *(píldora Home)*: vuelve directo a Inicio desde cualquier app.
- **Pantalla de Bloqueo + Doble Toque para Despertar (*Double-Tap to Wake*)**:
  - Bloqueo instantáneo con **doble toque en la barra superior**, desde el mosaico **Bloquear** o por **auto-bloqueo** configurable (`30 s`, `60 s`, `5 min`, `OFF`).
  - En modo reposo apaga el *backlight* (`EXIO2 = 0`) manteniendo Wi-Fi, BLE HID y notificaciones activas; **doble toque sobre el panel táctil GT911 (`GPIO 4`)** enciende la Pantalla de Bloqueo (reloj `Doto 48`, fecha y vista previa de mensajes) y **deslizar hacia arriba** desbloquea.

### Ecosistema Teléfono (YouTube Music, BLE HID y Notificaciones)
- **Control Multimedia Nativo Bluetooth 5.0 LE HID**: anuncia un control *Consumer Control* (`Play/Pausa`, `Anterior`, `Siguiente`, `Vol+`, `Vol-`, `Silencio`) que controla directamente YouTube Music en Android/iOS sin instalar apps extra.
- **Emparejamiento QR + Puente Web Integrado (`http://<IP>/ytm`)**: genera un código QR real en pantalla (`qrcodegen.c`) para abrir el puente móvil, lanzar YouTube Music, enviar metadatos (`POST /api/meta`), bloquear/despertar el ESP32 y ver respuestas en vivo.
- **Centro de Notificaciones y Respuestas Rápidas (`notif_center.h`)**: recibe mensajes vía **HTTP (`POST /api/notify`)** o **BLE GATT (`0xFFF0 / 0xFFF1`)**, muestra alertas con el banner *Toast* superior, los agrupa en el panel desplegable y permite responder con frases rápidas o teclado táctil de 5 filas (devolviendo respuestas por BLE `0xFFF2` y HTTP `/api/replies`).

### Aplicaciones Integradas y Almacenamiento
- **MetroNet v2.0 Híbrido (`web_engine.h`, `micro_js.h`, `scripts/metronet_pro.mjs`)**:
  - **Modo Nativo Autónomo (ESP32-S3):** parser streaming HTML/CSS/XML/RSS + `<![CDATA[...]]>` + elementos interactivos (`<input>`, `<button onclick>`, `<code>`, `<hr>`, estilos CSS inline/`<style>`) + intérprete **Micro-JS** embebido (`getElementById`, `.innerText`, `.value`, `.style`, `alert`, `sys.*`), ideal para sitios **Astro**, wikis, RSS y *web-apps* offline en MicroSD (`app://demo`).
  - **Modo PRO Inalámbrico (Chromium/Edge remoto):** puente Node.js sin dependencias (`scripts/start_metronet_pro.ps1`, desplegable en PC, Raspberry Pi o VPS) que renderiza cualquier web moderna HTML5/CSS3/JS a 800×388 en escala táctil móvil y la transmite en RGB565 directo a PSRAM por Wi-Fi con soporte de toques, scroll y teclado.
- **Calendario y Notas (`pim_storage.h`)**: persistencia dual en MicroSD (`/data/*.json`) con respaldo automático en NVS.
- **Motor de Temas (`theme_engine.h`)**: 6 temas integrados (Nothing Metro, Metro Classic, Navidad, Año Nuevo, Halloween, Cumpleaños) con detección automática por fecha NTP y soporte `/themes/custom.json`.
- **MicroSD Hot-Plug por SPI crudo (`CMD0`)**: sonda de `< 0.3 ms` en Core 0 sin asignaciones VFS que monta/desmonta la tarjeta en vivo sin reiniciar.
- **Protección de desgaste Flash/NVS + Autoreconexión Wi-Fi**: `OSConfig::save()` solo escribe claves modificadas y Wi-Fi reconecta automáticamente con *backoff* exponencial (`5 s → 15 s → 30 s`).

### Telemetría PC, Control Remoto y Capturas de Pantalla (`dev_bridge.h`)
- **Puente Dual USB Serial + Wi-Fi HTTP**: permite inspeccionar telemetría JSON en vivo (`FPS`, `VSYNC`, `SRAM libre/bloque mayor`, `PSRAM`, `Wi-Fi/RSSI`, `NTP`, `SD`, errores TLS), navegar entre pantallas (`NAV home|apps|wifi|ble|themes|sys|ytm|web|cal|notes`, `BACK`, `LOCK`, `WAKE`, `OTA_CHECK`, `REBOOT`, `RECOVERY`) y descargar **capturas de pantalla 800×480 RGB565 exactas** directamente del framebuffer hardware (`front_fb`) vía HTTP (`GET /api/screenshot.bmp`), USB Serial (`DEV:SCREEN`) o guardándolas en MicroSD (`/screenshots/shot_*.bmp`).
- **Herramienta CLI para PC (`scripts/dev_ctl.ps1`)**: soporta auto-detección de puerto COM o dirección IP (`-Ip <IP>`), conversión automática a `.png` y el token de API (`-Action token` por USB / `-Token <token>` por Wi-Fi).
- **API Token (seguridad)**: todos los endpoints de control/telemetría Wi-Fi (`/api/dev`, `/api/lock`, `/api/cmd`, `/api/telemetry`, `/api/screenshot.bmp`, `/api/state`, `/api/replies`, `/dev`) exigen un token por dispositivo (cabecera `X-Metro-Token` o `?token=`), generado en el primer arranque y guardado en NVS. Se obtiene por USB Serial con `DEV:TOKEN` (o `dev_ctl.ps1 -Action token`) y viaja embebido en las páginas `/ytm` y `/dev` (el QR de pairing lo entrega al teléfono). Las acciones de control ahora son **POST** (blindaje CSRF). `/api/notify` y `/api/meta` siguen abiertos para integraciones (MacroDroid/Tasker) pero sanitizan y limitan sus campos.

### Entorno Táctil Recovery v2.2 (`factory` @ 2 MB) y Dual-OTA Wi-Fi
- **Recovery interactivo completo**: arrancar `ota_0`/`ota_1`, flashear `/os/nothing_metro.bin` desde MicroSD con barra de progreso, **Factory Reset (NVS)** con confirmación, **Diagnósticos de Hardware** (CPU, test de integridad PSRAM de 256 KB, escáner bus I²C, test RGB de colores y cruceta táctil GT911) y **Modo Boot USB/UART ROM real** (`esp32s3_rom_boot.c` mediante `RTC_CNTL_FORCE_DOWNLOAD_BOOT` + `esp_rom_software_reset_system()`).
- **Actualizador Dual-OTA Wi-Fi (`ota_updater.h`)**: descarga y verifica binarios ESP32 (`0xE9` + **SHA-256 contra `latest.json`**) directamente sobre la partición inactiva (`ota_0 ↔ ota_1`, 6 MB c/u) con reinicio seguro; si el hash del manifiesto no coincide, la imagen se rechaza sin tocar la Flash.

---

## Arquitectura del Repositorio

```text
MetroSlashOS/
├── .github/workflows/
│   └── release-ota.yml             # CI/CD: compila y publica metroslash_os.bin + latest.json en Releases
├── config/
│   ├── partitions_16mb.csv         # 16 MB: factory (2MB) + ota_0 (6MB) + ota_1 (6MB) + spiffs (1.9MB)
│   └── lv_conf.h                   # Configuración LVGL 9.2.2
├── libs/Waveshare7HAL/src/
│   ├── Waveshare7HAL.h             # HAL ST7262 RGB, GT911, CH422G/CH32V003, sonda MicroSD CMD0
│   ├── rgb_antitear.{h,c}          # Driver C Dual-FB VSYNC + esp_cache_msync por filas sucias
│   ├── rgb_transition.{h,c}        # Compositor C de transiciones hardware a 39.5 FPS
│   └── esp32s3_rom_boot.{h,c}      # Reinicio digital SW_SYS_RST hacia Mask ROM Download Mode
├── firmware/
│   ├── bootloader/bootloader.ino   # Partición factory (2 MB): Touch Recovery v2.6.0
│   ├── os/                         # ⭐ SO productivo (C++/LVGL 9) — línea v3.1.0
│   │   ├── os.ino                  # Entrypoint Dual-FB VSYNC 16 MHz + Standby GT911
│   │   └── src/
│   │       ├── core/               # os_config.h (NVS wear-guard), theme_engine.h, pim_storage.h
│   │       ├── services/           # net_services.h, ytm_bridge.h (BLE HID + HTTP + GATT 0xFFF0),
│   │       │                       # notif_center.h, web_engine.h, ota_updater.h, dev_bridge.h
│   │       ├── ui/                 # app_interface.h, ui_kit.{h,cpp}, ui_shell.{h,cpp}, qrcodegen.{h,c}
│   │       ├── apps/               # app_home.cpp, app_settings.cpp, app_browser.cpp,
│   │       │                       # app_calendar.cpp, app_notes.cpp, app_ytmusic.cpp
│   │       └── fonts/              # 6 fuentes NothingOS sin compresión (bitmap_format=0)
│   └── os_c/                       # Variante experimental 100% C puro (0% LVGL, FreeRTOS + ESP-IDF)
├── assets/fonts/                   # Fuentes TTF fuente
├── sdcard/                         # Estructura raíz lista para MicroSD FAT32
└── scripts/
    ├── build.ps1                   # Compila bootloader y OS en -O2 (exporta sdcard/os/nothing_metro.bin)
    ├── flash.ps1                   # Flashea los 16 MB completos por USB/UART con esptool
    ├── prepare_sdcard.ps1          # Formatea MicroSD (>32 GB incluida) a MBR+FAT32 y copia sdcard/
    ├── dev_ctl.ps1                 # Telemetría PC, control remoto y capturas BMP/PNG (USB o Wi-Fi)
    └── gen_fonts.ps1               # Regenera las fuentes C LVGL v9
```

---

## Mapa de Particiones (16 MB Flash) y Notas de Hardware

| Partición | Offset | Tamaño | Uso |
| :--- | :--- | :--- | :--- |
| `nvs` / `otadata` | `0x009000` | 28 KB | Ajustes NVS y selector de arranque OTA |
| `app0` (`factory`) | `0x010000` | **2 MB** | Recovery táctil (flasheo SD, diagnósticos, Modo Boot ROM) |
| `app1` (`ota_0`) | `0x210000` | **6 MB** | Slot principal MetroSlashOS |
| `app2` (`ota_1`) | `0x810000` | **6 MB** | Slot secundario Dual-OTA A/B |
| `spiffs` | `0xE10000` | 1.93 MB | Almacenamiento interno auxiliar |

- **Bluetooth en ESP32-S3:** el silicio solo integra **Bluetooth 5.0 LE (BLE)** (no incluye Bluetooth Classic A2DP/AVRCP). El control multimedia usa **BLE HID** nativo y los metadatos/notificaciones entran por **HTTP (`/api/meta`, `/api/notify`)** o **BLE GATT (`0xFFF0 / 0xFFF1`)**.
- **Botón `BOOT` (`GPIO 0`) vs Táctil (`GPIO 4`):** en la Waveshare 7", `GPIO 0` está compartido con el bit verde `G3` del bus paralelo RGB, por lo que no se usa como interrupción durante el refresco; el despertar por doble toque usa el pin dedicado `GPIO 4` del GT911.

---

## Comandos Rápidos (Windows PowerShell)

```powershell
# Compilar Recovery + OS (-O2) y exportar binario MicroSD
powershell -ExecutionPolicy Bypass -File .\scripts\build.ps1 -Target all

# Compilar solo el OS (incremental rápido)
powershell -ExecutionPolicy Bypass -File .\scripts\build.ps1 -Target os

# Flashear 16 MB completos por USB/UART (ajusta el puerto COM)
powershell -ExecutionPolicy Bypass -File .\scripts\flash.ps1 -Port COM5 -Baud 460800

# Preparar MicroSD (MBR + FAT32) o solo copiar archivos si ya es FAT32
powershell -ExecutionPolicy Bypass -File .\scripts\prepare_sdcard.ps1 -DriveLetter D -CopyOnly

# DevBridge: telemetría, control remoto y captura de pantalla PNG (por USB o Wi-Fi)
powershell -ExecutionPolicy Bypass -File .\scripts\dev_ctl.ps1 -Action stat
powershell -ExecutionPolicy Bypass -File .\scripts\dev_ctl.ps1 -Action token        # leer API token por USB
powershell -ExecutionPolicy Bypass -File .\scripts\dev_ctl.ps1 -Ip 192.168.1.50 -Token <API_TOKEN> -Action screenshot -Out .\shot.png
powershell -ExecutionPolicy Bypass -File .\scripts\dev_ctl.ps1 -Ip 192.168.1.50 -Token <API_TOKEN> -Action nav -Arg sys
```

---

## Integración Rápida con Teléfono (Android / MacroDroid / Tasker)

1. Conecta el ESP32-S3 al Wi-Fi y abre **YouTube Music** para escanear el código QR (`http://<IP>/ytm`).
2. Vincula **`MetroSlashOS-S3`** en los ajustes Bluetooth de tu teléfono para control multimedia directo.
3. Para automatizar notificaciones y canciones en vivo desde Android:
   - **Notificaciones:** `POST http://<IP>/api/notify` con parámetros `app`, `sender`, `msg` (o escribe `APP|REMITENTE|MENSAJE` en BLE GATT `0xFFF0 / 0xFFF1`).
   - **Metadatos de canción:** `POST http://<IP>/api/meta` con `title`, `artist`, `album` (o `META|TÍTULO|ARTISTA|ÁLBUM` en BLE GATT `0xFFF1`).
   - **Leer respuestas enviadas desde el ESP32:** `GET http://<IP>/api/replies?token=<API_TOKEN>` (o suscripción Notify en BLE `0xFFF2`).
   - **Comandos de control DevBridge:** `POST http://<IP>/api/dev?token=<API_TOKEN>&cmd=<COMANDO>` (obligatorio: token + POST desde v3.1.0).

---

## Contribuir, Seguridad y Licencia

- **Contribuciones:** lee [`CONTRIBUTING.md`](CONTRIBUTING.md) — todo cambio debe compilar limpio con `build.ps1 -Target os`.
- **Vulnerabilidades:** no abras issues públicos; usa [GitHub Security Advisories](https://github.com/bm0x/MetroSlashOS/security/advisories/new) (política completa en [`SECURITY.md`](SECURITY.md)).
- **Historial de versiones:** [`CHANGELOG.md`](CHANGELOG.md).
- **Rendimiento (medición y experimentos):** [`PERFORMANCE.md`](PERFORMANCE.md).

### Licencia

Este proyecto se distribuye bajo **GNU General Public License v3.0** — ver [`LICENSE`](LICENSE).

Terceros (sus licencias se mantienen intactas):
- `firmware/os/src/ui/qrcodegen.{c,h}` — MIT, © Project Nayuki.
- `assets/fonts/` (Doto, Space Grotesk, Space Mono) — SIL Open Font License 1.1 de sus autores.
- LVGL 9.2.2, ArduinoJson, ESP-IDF/Arduino-ESP32 — sus licencias originales (MIT/LGPL/Apache).
