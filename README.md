# NOTHING // METRO OS v1.6

Sistema operativo gráfico modular para **Waveshare ESP32-S3-Touch-LCD-7** (800×480 RGB565 @ 22 MHz, táctil capacitivo GT911, 16 MB Flash, 8 MB PSRAM, MicroSD con Hot-Plug automático), combinando **Metro UI (Windows 10 Mobile)** con la estética y tipografía **NothingOS** (`Doto`, `Space Grotesk`, `Space Mono`) sobre **LVGL 9.2.2** compilado en **`-O2`** con renderizado en SRAM interna.

## Arquitectura Modular del Repositorio

```text
nothing-metro-os/
├── config/
│   ├── partitions_16mb.csv       # Mapa 16 MB: factory (2MB) + dual OTA A/B ota_0/ota_1 (6MB c/u)
│   └── lv_conf.h                 # Configuración LVGL 9.2.2
├── libs/Waveshare7HAL/           # HAL compartido (ST7262 RGB, GT911, CH422G/CH32V003, Hot-Plug SD)
├── firmware/
│   ├── bootloader/               # Partición factory (2 MB): Mini-Bootloader / Recovery MicroSD
│   └── os/                       # Partición ota_0 (6 MB): Nothing-Metro OS v1.6
│       ├── os.ino                # Entrypoint 22MHz RGB + draw buffer en SRAM interna + Hot-Plug SD
│       └── src/
│           ├── core/             # os_config.h (NVS), theme_engine.h (6 temas), pim_storage.h
│           ├── services/         # net_services.h (Wi-Fi/NTP/BLE 5.0), web_engine.h (MetroNet v1.6)
│           ├── ui/               # app_interface.h (IApp), ui_kit.{h,cpp}, ui_shell.{h,cpp}
│           ├── apps/             # Módulos independientes (1 sola app viva en RAM a la vez)
│           │   ├── app_home.cpp      # Mosaicos Live Tiles + Lista de Apps A-Z
│           │   ├── app_settings.cpp  # Wi-Fi, BLE 5.0, Temas, Apps, Sistema (Reiniciar/Apagar/Recovery)
│           │   ├── app_browser.cpp   # MetroNet HTML/XML/RSS + enlaces táctiles + archivos SD
│           │   ├── app_calendar.cpp  # Calendario mensual interactivo + eventos
│           │   ├── app_notes.cpp     # Bloc de notas persistente (MicroSD + NVS)
│           │   └── app_ytmusic.cpp   # YouTube Music Hub & Companion
│           └── fonts/            # 6 fuentes NothingOS sin compresión (bitmap_format=0)
├── assets/fonts/                 # Fuentes TTF originales
├── sdcard/                       # Contenido raíz listo para copiar a MicroSD FAT32
│   ├── os/nothing_metro.bin
│   ├── themes/custom.json
│   └── web/{bookmarks.json, saved/bienvenida.html}
└── scripts/
    ├── build.ps1                 # Compila en -O2 y exporta sdcard/os/nothing_metro.bin
    ├── flash.ps1                 # Flashea el mapa completo de 16 MB
    ├── prepare_sdcard.ps1        # Formatea MicroSD (>32 GB incluida) a MBR+FAT32 y copia sdcard/
    └── gen_fonts.ps1             # Regenera fuentes NothingOS LVGL v9
```

## Comandos rápidos

```powershell
# Compilar todo (o -Target os / -Target bootloader)
powershell -ExecutionPolicy Bypass -File .\scripts\build.ps1

# Flashear 16 MB completos en el puerto COM detectado
powershell -ExecutionPolicy Bypass -File .\scripts\flash.ps1 -Port COM5

# Preparar MicroSD en MBR + FAT32 y copiar archivos de v1.6 (o -CopyOnly si ya es FAT32)
powershell -ExecutionPolicy Bypass -File .\scripts\prepare_sdcard.ps1 -DriveLetter D
```
