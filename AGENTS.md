# MetroSlashOS — Especificación de Hardware y Arquitectura (ESP-IDF Puro)

Este documento define las **reglas permanentes, prohibiciones estrictas, pinout exacto y arquitectura obligatoria** para cualquier agente o desarrollador que trabaje en **MetroSlashOS** sobre la placa **Waveshare ESP32-S3-Touch-LCD-7 (800×480)**.

---

## 1. Prohibiciones Estrictas (Permanentes — No Negociables)

- **PROHIBIDO usar Arduino**: nada de `Arduino.h`, `arduino-esp32`, `setup()`, `loop()`, ni `platformio.ini` con framework Arduino. El proyecto es **100% ESP-IDF puro (v5.3+ / v6.x)**.
- **PROHIBIDO usar frameworks gráficos pesados de terceros**: nada de **LVGL** (ni v8 ni v9), LovyanGFX, TFT_eSPI, Arduino_GFX ni SquareLine Studio. Toda la interfaz se dibuja mediante nuestro motor propio **`gfx_core`** + **`ms_shell`**.
- **PROHIBIDO usar el driver I2C legado** (`driver/i2c.h`). Usar exclusivamente el driver moderno **`driver/i2c_master.h`** de ESP-IDF v5+.
- **PROHIBIDO asignar un framebuffer completo de pantalla en PSRAM**. Cero tráfico DMA del controlador LCD RGB hacia la PSRAM.
- **PROHIBIDO leer Flash (`.rodata`), usar `malloc`/`free`, `snprintf` o bloquear desde el callback de renderizado del LCD en Core 1**. Todo lo accedido por la ISR del LCD debe vivir en `IRAM_ATTR` (código) y `DRAM_ATTR` (datos/cadenas/fuentes).

---

## 2. Hardware Exacto: Waveshare ESP32-S3-Touch-LCD-7

| Recurso | Especificación |
|---|---|
| **MCU** | ESP32-S3 (dual-core Xtensa LX7 @ **240 MHz**) |
| **Flash** | **16 MB QIO @ 80 MHz** |
| **PSRAM** | **8 MB Octal PSRAM @ 80 MHz** (uso exclusivo para datos de apps, buffers de red/Wi-Fi y asignaciones `> 512 B`; **NUNCA** para DMA del LCD) |
| **Pantalla** | 7.0" RGB565 paralelo 16-bit, **800 × 480 px** |
| **Puerto USB-Serial (PC)** | CH343 en `COM5` (flasheo a `460800`, monitor a `115200`) |

### 2.1 Pinout Pantalla RGB565 (800×480, 16-bit)
- **Control**:
  - `PCLK = GPIO 7`
  - `VSYNC = GPIO 3`
  - `HSYNC = GPIO 46`
  - `DE = GPIO 5`
  - `DISP = GPIO_NUM_NC` (`-1`)
- **Bus de Datos D0..D15 (B3..B7, G2..G7, R3..R7)**:
  ```c
  { 14, 38, 18, 17, 10, 39, 0, 45, 48, 47, 21, 1, 2, 42, 41, 40 }
  ```
- **Timings Seguros (Cero FIFO Underrun)**:
  - `pclk_hz = 14 * 1000 * 1000` (**14 MHz**, ~34.2 FPS reales)
  - `hsync_pulse_width = 4`, `hsync_back_porch = 8`, `hsync_front_porch = 8`
  - `vsync_pulse_width = 4`, `vsync_back_porch = 8`, `vsync_front_porch = 8`
  - `pclk_active_neg = 1`
  - En ESP-IDF v6.0+, configurar `.in_color_format = LCD_COLOR_FMT_RGB565` y `.out_color_format = LCD_COLOR_FMT_RGB565` (en IDF v5.x usar `.bits_per_pixel = 16`).

### 2.2 Bus I2C Compartido (`driver/i2c_master.h`)
- `SDA = GPIO 8`, `SCL = GPIO 9`, frecuencia **400 kHz** (`I2C_NUM_0`, pull-ups internos habilitados, `glitch_ignore_cnt = 7`).

### 2.3 Expansor I2C CH422G (CRÍTICO — Inicializar ANTES que LCD y Táctil)
El CH422G expone direcciones I2C de 7 bits distintas según la función:
- **`0x24`**: Registro de modo (`0x01` habilita salidas `IO0–IO7`).
- **`0x38`**: Registro de salida `EXIO`:
  - `EXIO1` (bit 1, `0x02`) = `TP_RST` (Reset táctil GT911)
  - `EXIO2` (bit 2, `0x04`) = `LCD_BL` (Backlight ON/OFF)
  - `EXIO3` (bit 3, `0x08`) = `LCD_RST` (Reset panel LCD)
  - `EXIO4` (bit 4, `0x10`) = `SD_CS` (Chip Select MicroSD)
- **Secuencia determinista de reset (`ch422g_reset_lcd_and_touch`)**:
  1. Configurar `GPIO 4` (`TP_INT`) como salida en `LOW` para forzar la dirección I2C **`0x5D`** del GT911.
  2. Poner `TP_RST = 0`, `LCD_RST = 0`, `LCD_BL = 1`, `SD_CS = 1` durante 20 ms.
  3. Liberar `TP_RST = 1` y `LCD_RST = 1` (con `GPIO 4` todavía en `LOW`) durante 10 ms.
  4. Liberar `GPIO 4` con `gpio_reset_pin(GPIO_NUM_4)` (evita advertencias de conflicto GPIO en IDF v6) y esperar 60 ms antes de hablar con el GT911.

### 2.4 Táctil Capacitivo GT911 (`0x5D`)
- `INT = GPIO 4` (`GPIO_INTR_NEGEDGE` notificando a la tarea de Core 0, con fallback de 30 ms).
- `RST` controlado vía CH422G `EXIO1`.
- Driver mínimo propio sobre `driver/i2c_master.h`: leer estado en `0x814E`, leer coordenadas `(X, Y)` en `0x8150` y limpiar `0x814E = 0x00`. Nunca ejecutar I2C ni bloquear en Core 1.

---

## 3. Arquitectura Gráfica Zero-Framebuffer y Aislamiento de Núcleos

### 3.1 Modo Zero-Framebuffer (`components/display_rgb` + `components/gfx_core`)
- Configurar `esp_lcd_rgb_panel_config_t` con:
  - `flags.no_fb = 1` y `num_fbs = 0`
  - `bounce_buffer_size_px = 800 * 16` (16 líneas = 25.6 KB por bounce buffer en **SRAM interna DMA**: `MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA`).
  - `CONFIG_LCD_RGB_ISR_IRAM_SAFE=y` y `CONFIG_LCD_RGB_RESTART_IN_VSYNC=y`.
- Presupuesto de tiempo por franja de 16 líneas a 14 MHz PCLK: **`~937 µs`**. Mantener siempre `peak_strip_us < 650 µs`.
- Comunicación **Core 0 → Core 1**: doble buffer lock-free en `DRAM_ATTR` (`s_buf[2]` + `atomic_int s_active` con `memory_order_release` / `memory_order_acquire`).
- **Fuente bitmap 8×8**: residente en `DRAM_ATTR` (`ASCII 0x20..0x7E` únicamente; **no usar acentos ni símbolos UTF-8 no ASCII** en cadenas renderizadas por `gfx_core`).

### 3.2 Aislamiento Estricto de Núcleos (FreeRTOS Nativo)
- **Core 1 (Tiempo Real Gráfico Exclusivo)**:
  - Inicialización del panel RGB (`display_rgb_start_on_core1`), ISR del DMA/bounce buffer y callback `IRAM_ATTR on_bounce_empty` (`ms_shell_render_strip_isr`).
  - Prohibido ejecutar Wi-Fi, LwIP, I2C, NVS o tareas de aplicación en Core 1.
- **Core 0 (Sistema, E/S y Red)**:
  - Bus I2C (`ch422g`, `gt911`), gestor de arranque dual (`ms_boot`), NVS, Wi-Fi nativo (`ms_wifi`, afinidad estricta Core 0), LwIP TCP/IP (afinidad Core 0) y lógica de aplicaciones.

---

## 4. Arranque Dual (Normal / Recovery) y Tabla de Particiones (16 MB)

Sin mini-bootloader Arduino externo: se usa el bootloader nativo de ESP-IDF con `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`, `partitions.csv` y el guardia RTC+NVS (`components/ms_boot`).

| Partición | Tipo | Offset | Tamaño | Uso |
|---|---|---|---|---|
| `nvs` | `data/nvs` | `0x9000` | 64 KB | Contadores de arranque/crash y configuración |
| `otadata` | `data/ota` | `0x19000` | 8 KB | Selección de slot activo OTA A/B |
| `phy_init` | `data/phy` | `0x1b000` | 4 KB | Calibración RF |
| `coredump` | `data/coredump` | `0x1c000` | 64 KB | Volcado ELF en Flash ante fallos |
| `ota_0` | `app/ota_0` | `0x30000` | 4 MB | Ranura principal A |
| `ota_1` | `app/ota_1` | `0x43000` | 4 MB | Ranura secundaria B / Rollback |
| `storage` | `data/spiffs` | `0x830000` | ~7.8 MB | Almacenamiento persistente |

### Modos de Arranque
- **Modo Normal (`MS_BOOT_MODE_NORMAL`)**: arranca el menú limpio de MetroSlashOS y activa Wi-Fi nativo en Core 0. Tras 5 segundos estables llama a `ms_boot_confirm_healthy()` para desarmar el rollback OTA y reiniciar el contador de fallos.
- **Modo Recovery / Core Test (`MS_BOOT_MODE_RECOVERY`)**: mantiene **Wi-Fi apagado**, expone prueba táctil/core y herramientas seguras (`ARRANCAR OS`, `LIMPIAR NVS`, `ROLLBACK OTA`, `REINICIAR`). Se activa por:
  1. Solicitud explícita desde la UI (`ms_boot_reboot_to_recovery()` vía RTC `noinit`).
  2. Mantener la pantalla pulsada durante el arranque temprano.
  3. Protección automática de boot-loop (`>= 2` reinicios anómalos consecutivos).

---

## 5. Estructura Modular del Proyecto

```text
MetroSlashOS/
├── AGENTS.md                  # Reglas permanentes de hardware y arquitectura
├── CMakeLists.txt             # Proyecto ESP-IDF puro (metroslash_idf)
├── partitions.csv             # Tabla de particiones 16 MB (OTA A/B + CoreDump)
├── sdkconfig.defaults         # Configuración base ESP32-S3, PSRAM, IRAM, Core 0 Wi-Fi
├── main/
│   └── app_main.c             # Orquestador de arranque y tarea Core 0
└── components/
    ├── ch422g/                # Expansor I2C 0x24/0x38 (driver/i2c_master.h)
    ├── gt911/                 # Táctil 0x5D por interrupción GPIO 4 (Core 0)
    ├── gfx_core/              # Primitivas IRAM_ATTR + fuente 8x8 DRAM_ATTR
    ├── display_rgb/           # Panel RGB565 Zero-Framebuffer fijado a Core 1
    ├── ms_boot/               # Arranque dual Normal/Recovery + NVS + OTA guard
    ├── ms_wifi/               # Servicio Wi-Fi STA nativo aislado en Core 0
    └── ms_shell/              # Menú limpio y gestor de vistas lock-free
```

### Filosofía de Aplicaciones
- El menú principal arranca **limpio**, sin aplicaciones legadas pesadas.
- Cada nueva aplicación nativa se construye desde cero como componente modular ESP-IDF con estado lock-free en `DRAM_ATTR`, lógica en Core 0 y renderizado ligero por franjas en Core 1.

---

## 6. Flujo Local de Compilación, Flasheo y Verificación (Windows / ESP-IDF v6.1.1)

Siempre usar la ruta física real (`C:\Users\Rafael\.gemini\antigravity\scratch\MetroSlashOS`, evitando el enlace simbólico con tilde) y cargar el perfil PowerShell de ESP-IDF v6.1.1:

```powershell
# 1. Compilar (si cambió sdkconfig.defaults, borrar primero sdkconfig)
powershell.exe -NoProfile -ExecutionPolicy Bypass -Command ". 'C:\Espressif\tools\Microsoft.v6.1.1.PowerShell_profile.ps1'; Set-Location 'C:\Users\Rafael\.gemini\antigravity\scratch\MetroSlashOS'; idf.py build"

# 2. Flashear en COM5
powershell.exe -NoProfile -ExecutionPolicy Bypass -Command ". 'C:\Espressif\tools\Microsoft.v6.1.1.PowerShell_profile.ps1'; Set-Location 'C:\Users\Rafael\.gemini\antigravity\scratch\MetroSlashOS'; idf.py -p COM5 -b 460800 flash"
```

- Al leer el puerto serie (`COM5`, `115200`) desde PowerShell sin reiniciar la placa, abrir `System.IO.Ports.SerialPort` con `DtrEnable = $false` y `RtsEnable = $false`.
- Criterio de aceptación obligatorio tras cada cambio: **0 errores, 0 warnings**, `~34.2 FPS` estables, `peak_strip_us < 650 us / 937 us`, cero mensajes de FIFO underrun y confirmación de arranque saludable.
