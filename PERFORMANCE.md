# Rendimiento — MetroSlashOS

Notas de optimización, cómo medir y experimentos pendientes de validación en hardware.

## Cómo medir

- **En pantalla (Ajustes → Sistema) o por DevBridge**:
  - `g_osCurrentFps` — FPS reales de VSYNC del panel (cadencia de scanout).
  - `g_osRenderFps` — frames que LVGL realmente renderizó (trabajo útil).
  - `powershell -File .\scripts\dev_ctl.ps1 -Action stat` (USB) o
    `-Ip <IP> -Token <TOKEN> -Action stat` (Wi-Fi) devuelve el JSON con ambos.
- **Metodología**: medir baseline → aplicar 1 cambio → medir → comparar.
  Nunca varios cambios a la vez. Anotar también SRAM/PSRAM libre en el JSON.

## Aplicado en v3.1.0 (verificable por compilación)

| Cambio | Dónde | Por qué |
| :--- | :--- | :--- |
| `UIKit::setLabelIfChanged()` | `ui_kit.{h,cpp}`, `app_home.cpp`, `ui_shell.cpp`, `app_ytmusic.cpp` | `lv_label_set_text()` invalida y realloca SIEMPRE; a 1 Hz con texto idéntico es puro desperdicio de CPU y heap. |
| Allocator LVGL híbrido | `core/lv_mem_psram.c` | Objetos pequeños (los que LVGL recorre aleatoriamente cada tick) en SRAM interna; buffers grandes en PSRAM. Reserva de 160 KB de SRAM intacta para mbedTLS/DMA. |
| Sin `String` en ticks de 1 Hz | `app_home.cpp`, `app_ytmusic.cpp` | `snprintf` a buffer de pila en vez de concatenación con heap. |
| HID release sin bloquear | `ytm_bridge.h` `sendMediaKey()` | El `delay(28)` en callbacks de clic congelaba la UI 28 ms por toque; ahora es un timer one-shot de LVGL en Core 1 (en Core 0 se mantiene el delay, es inocuo). |
| Sin `delay(350)` en Ajustes | `app_settings.cpp` | Bloqueaba el task de UI en el cambio de frecuencia de pantalla. |
| SdLockGuard / stack 8 KB | varios | Robustez que indirectamente evita latencias por contención de bus. |

## Pendiente de validación en hardware (no activable por código)

### 1. PSRAM a 120 MHz
El ancho de banda del bus octal es el techo real del proyecto. La frecuencia se fija
en la configuración del core (sdkconfig al compilar Arduino-ESP32), **no** desde el
sketch, y Arduino-ESP32 4.0.0 no expone menú para ello en `boards.txt`.

Para experimentarlo hace falta reconstruir el core con `CONFIG_SPIRAM_SPEED_120M`
(ESP-IDF soporta 120 MHz en PSRAM octal del S3 según el módulo). Riesgo: si la
PSRAM del módulo no aguanta 120 MHz, el arranque falla ANTES de que el Boot Guard
pueda actuar (no hay rollback posible en la init de PSRAM) → requiere flasheo USB
de recuperación. Validar solo con el dispositivo en mano.

### 2. pixel clock 16 MHz + más líneas DMA
El FPS del panel = `pclk / (800×480)`: 14 MHz ≈ 36-40 FPS, 16 MHz ≈ 41-43 FPS.
El mecanismo seguro de prueba ya existe: `boot_guard_set_display_trial()`
(auto-revert en 10 s desde Ajustes → Sistema). Antes de intentarlo, subir los
bounce buffers DMA de 12 a 16-24 líneas en `rgb_antitear.c` para dar margen.
18 MHz glitcheó en pruebas previas; 16 MHz con más líneas es el siguiente paso.

### 3. `-O3` / LTO
Hay flash de sobra (≈37% usado). Probar `compiler.optimization_flags=-O3` (y LTO
si el core lo permite) midiendo FPS y tamaño. Reversible por build.

### 4. Segundo draw unit
`LV_DRAW_SW_DRAW_UNIT_CNT 1` + `LV_USE_OS NONE`: render monocorde en Core 1.
Un segundo unit con `LV_OS_FREERTOS` podría paralelizar el render, pero Core 0
está reservado a radio/NVS y la ganancia es dudosa frente al riesgo. Solo si las
técnicas 1–3 no bastan.

### 5. Refactor de invalidaciones
Auditar qué widgets se invalidan con área completa cuando cambian poco (barras,
chips). LVGL 9 DIRECT mode ya limita el área al objeto invalidado, pero los
contenedores con `opa` translúcida fuerzan recomposición de fondo.
