# NOTHING // METRO OS v1.0

Sistema operativo gráfico embebido para **Waveshare ESP32-S3-Touch-LCD-7** (800×480 RGB565, táctil capacitivo GT911, 16 MB Flash, 8 MB PSRAM, MicroSD), combinando la retícula de **Metro UI (Windows 10 Mobile)** con la estética y tipografía de **NothingOS** (`Doto`, `Space Grotesk`, `Space Mono`) sobre **LVGL 9.2.2**.

## Estructura del Repositorio

```text
nothing-metro-os/
├── config/
│   ├── partitions_16mb.csv       # Mapa de particiones de 16 MB (única fuente de verdad)
│   └── lv_conf.h                 # Configuración LVGL 9.2.2 optimizada para PSRAM
├── libs/
│   └── Waveshare7HAL/            # Librería HAL compartida (ST7262 RGB, GT911, CH422G/CH32V003, SD)
├── firmware/
│   ├── bootloader/               # Partición factory (2 MB): Mini-Bootloader + actualizador MicroSD
│   └── os/                       # Partición ota_0 (6 MB): Nothing-Metro OS v1.0
│       ├── os.ino
│       └── src/
│           ├── core/             # os_config.h (NVS), theme_engine.h (6 temas estacionales)
│           ├── services/         # net_services.h (Wi-Fi, NTP, BLE 5.0, HTTP/HTTPS, YTM Companion)
│           ├── ui/               # ui_shell.h / ui_shell.cpp (Bootscreen, Mosaicos, Lista, Ajustes, Apps)
│           └── fonts/            # Fuentes LVGL v9 generadas desde assets/fonts/
├── assets/
│   └── fonts/                    # Fuentes TTF originales (Doto, Space Grotesk, Space Mono)
├── sdcard/                       # Archivos listos para copiar a la raíz de tu MicroSD (FAT32)
│   ├── os/nothing_metro.bin      # Exportado automáticamente por scripts/build.ps1
│   └── themes/custom.json        # Override opcional de color desde MicroSD
└── scripts/
    ├── build.ps1                 # Compila Mini-Bootloader + OS y exporta sdcard/os/nothing_metro.bin
    ├── flash.ps1                 # Flashea el mapa completo de 16 MB a la ESP32-S3 (ej. COM5)
    ├── prepare_sdcard.ps1        # Formatea MicroSD (>32 GB incluida) a MBR + FAT32 y copia archivos
    └── gen_fonts.ps1             # Regenera las 6 fuentes LVGL con soporte completo en español
```

## Compilar, Flashear y Preparar MicroSD

```powershell
# 1. Compilar Mini-Bootloader + Nothing-Metro OS + exportar binario para MicroSD
powershell -ExecutionPolicy Bypass -File .\scripts\build.ps1

# 2. Flashear imagen completa de 16 MB en COM5
powershell -ExecutionPolicy Bypass -File .\scripts\flash.ps1 -Port COM5

# 3. Formatear MicroSD a MBR + FAT32 (compatible con 64/128/256 GB) y copiar archivos
powershell -ExecutionPolicy Bypass -File .\scripts\prepare_sdcard.ps1 -DriveLetter D
```

## Mapa de Particiones (16 MB Flash)
| Partición | Offset | Tamaño | Función |
| :--- | :--- | :--- | :--- |
| `nvs` | `0x9000` | 20 KB | Red Wi-Fi, tema activo, cumpleaños, configuración por app |
| `otadata` | `0xe000` | 8 KB | Selección de arranque `factory` ↔ `ota_0` |
| `app0` (`factory`) | `0x10000` | **2 MB** | **Nothing-Metro Mini-Bootloader** (verifica/flashea `/os/nothing_metro.bin` desde MicroSD) |
| `app1` (`ota_0`) | `0x210000` | **6 MB** | **Nothing-Metro OS v1.0** |
| `app2` (`ota_1`) | `0x810000` | **6 MB** | Slot OTA secundario |
| `littlefs` | `0xE10000` | 1.93 MB | Almacenamiento interno auxiliar |
