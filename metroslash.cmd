@echo off
chcp 65001 >nul
setlocal EnableExtensions EnableDelayedExpansion

:: ============================================================================
:: METROSLASHOS - MENU INTERACTIVO CMD (BUILD | FLASH | DEVBRIDGE | SD | PRO)
:: ============================================================================
title MetroSlashOS - Consola de Herramientas CMD

set "ROOT=%~dp0"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"
set "SCRIPTS=%ROOT%\scripts"
set "PS=powershell.exe -NoProfile -ExecutionPolicy Bypass -File"

:: Valores por defecto de la sesion (COM_PORT=AUTO detecta ESP32-S3 por VID/PID!)
set "COM_PORT=AUTO"
set "BAUD=460800"
set "ESP_IP=192.168.100.145"
set "DEV_MODE=USB"
set "API_TOKEN=%METROSLASH_TOKEN%"
set "PRO_PORT=8787"

:MENU
set "DET_PORT="
set "DET_KIND="
for /f "usebackq tokens=1,2 delims=|" %%A in (`%PS% "%SCRIPTS%\detect_esp_port.ps1" 2^>nul`) do (
  set "DET_PORT=%%A"
  set "DET_KIND=%%B"
)

if /i "%COM_PORT%"=="AUTO" (
  if defined DET_PORT (
    set "USB_SHOW=AUTO -^> !DET_PORT! (!DET_KIND!)"
    set "ACT_PORT=!DET_PORT!"
  ) else (
    set "USB_SHOW=AUTO -^> NO DETECTADA (espera al conectar)"
    set "ACT_PORT=AUTO"
  )
) else (
  set "USB_SHOW=%COM_PORT% (fijo)"
  set "ACT_PORT=%COM_PORT%"
)

if defined API_TOKEN (set "TOK_SHOW=CONFIGURADO") else (set "TOK_SHOW=NO LEIDO")

cls
echo ============================================================================
echo   METROSLASHOS // MENU DE HERRAMIENTAS CMD
echo ============================================================================
echo   Carpeta  : %ROOT%
echo   USB      : !USB_SHOW! @ %BAUD% baud
echo   DevBridge: %DEV_MODE% (%ESP_IP%)   ^|   Token API: %TOK_SHOW%
echo ============================================================================
echo.
echo   [COMPILACION - build.ps1]
echo     1. Compilar TODO (Recovery + MetroSlashOS)
echo     2. Compilar solo MetroSlashOS (LVGL)
echo     3. Compilar solo Recovery / Bootloader
echo     4. Compilar MetroSlashOS Pure-C (experimental)
echo.
echo   [FLASHEO USB - flash.ps1]
echo     5. Flashear en !ACT_PORT! (preserva NVS / Wi-Fi)
echo     6. Flashear en !ACT_PORT! + BORRAR NVS (limpieza total)
echo     7. Compilar TODO + Flashear en !ACT_PORT!
echo.
echo   [DEVBRIDGE Y DIAGNOSTICO - dev_ctl.ps1]
echo     8. Ver telemetria (%DEV_MODE%)
echo     9. Capturar pantalla a PNG (%DEV_MODE%)
echo    10. Leer Token API por USB (para usar DevBridge por Wi-Fi)
echo    11. Enviar comando / navegacion remota (NAV / CMD)
echo.
echo   [HERRAMIENTAS Y SERVICIOS]
echo    12. Preparar MicroSD FAT32 / copiar binario (prepare_sdcard.ps1)
echo    13. Iniciar MetroNet PRO Bridge en puerto %PRO_PORT% (nueva ventana)
echo    14. Regenerar fuentes NothingOS (gen_fonts.ps1)
echo.
echo   [CONFIGURACION DE SESION]
echo     C. Seleccionar Puerto COM / volver a AUTO (omite Bluetooth)
echo     B. Cambiar Baudios (460800 / 921600 / 115200)
echo     I. Cambiar modo DevBridge (USB / WI-FI) e IP
echo     R. Redetectar placa USB ahora
echo     0. Salir
echo ============================================================================
echo.
set "OPT="
set /p "OPT=Selecciona una opcion: " || goto END
if not defined OPT goto MENU
set "OPT=%OPT: =%"

if "%OPT%"=="1"  goto BUILD_ALL
if "%OPT%"=="2"  goto BUILD_OS
if "%OPT%"=="3"  goto BUILD_BOOT
if "%OPT%"=="4"  goto BUILD_OSC
if "%OPT%"=="5"  goto FLASH_KEEP
if "%OPT%"=="6"  goto FLASH_WIPE
if "%OPT%"=="7"  goto BUILD_AND_FLASH
if "%OPT%"=="8"  goto DEV_STAT
if "%OPT%"=="9"  goto DEV_SCREEN
if "%OPT%"=="10" goto DEV_TOKEN
if "%OPT%"=="11" goto DEV_CMD
if "%OPT%"=="12" goto PREP_SD
if "%OPT%"=="13" goto START_PRO
if "%OPT%"=="14" goto GEN_FONTS
if /i "%OPT%"=="C" goto CFG_COM
if /i "%OPT%"=="B" goto CFG_BAUD
if /i "%OPT%"=="I" goto CFG_IP
if /i "%OPT%"=="R" goto MENU
if "%OPT%"=="0"  goto END

echo.
echo [!] Opcion no valida: %OPT%
timeout /t 2 >nul
goto MENU

:: ============================================================================
:: COMPILACION
:: ============================================================================
:BUILD_ALL
echo.
%PS% "%SCRIPTS%\build.ps1" -Target all
goto DONE_PAUSE

:BUILD_OS
echo.
%PS% "%SCRIPTS%\build.ps1" -Target os
goto DONE_PAUSE

:BUILD_BOOT
echo.
%PS% "%SCRIPTS%\build.ps1" -Target bootloader
goto DONE_PAUSE

:BUILD_OSC
echo.
%PS% "%SCRIPTS%\build.ps1" -Target os_c
goto DONE_PAUSE

:: ============================================================================
:: FLASHEO USB (DETECCION DINAMICA AUTOMATICA)
:: ============================================================================
:FLASH_KEEP
echo.
%PS% "%SCRIPTS%\flash.ps1" -Port %COM_PORT% -Baud %BAUD%
goto DONE_PAUSE

:FLASH_WIPE
echo.
echo [ATENCION] Esto borrara la particion NVS (Wi-Fi y configuracion guardada).
set "CONF="
set /p "CONF=Escribe SI para confirmar el flasheo con borrado NVS: " || goto MENU
if /i not "%CONF%"=="SI" (
  echo Operacion cancelada.
  goto DONE_PAUSE
)
echo.
%PS% "%SCRIPTS%\flash.ps1" -Port %COM_PORT% -Baud %BAUD% -WipeNvs
goto DONE_PAUSE

:BUILD_AND_FLASH
echo.
%PS% "%SCRIPTS%\build.ps1" -Target all
if errorlevel 1 (
  echo.
  echo [ERROR] La compilacion fallo. Flasheo cancelado.
  goto DONE_PAUSE
)
echo.
%PS% "%SCRIPTS%\flash.ps1" -Port %COM_PORT% -Baud %BAUD%
goto DONE_PAUSE

:: ============================================================================
:: DEVBRIDGE (USB / WI-FI)
:: ============================================================================
:DEV_STAT
echo.
if /i "%DEV_MODE%"=="WIFI" (
  %PS% "%SCRIPTS%\dev_ctl.ps1" -Ip %ESP_IP% -Action stat -Token "%API_TOKEN%"
) else (
  %PS% "%SCRIPTS%\dev_ctl.ps1" -Port %COM_PORT% -Action stat
)
goto DONE_PAUSE

:DEV_SCREEN
echo.
set "OUT_IMG=%ROOT%\screenshot.png"
set "CUSTOM_OUT="
set /p "CUSTOM_OUT=Archivo salida [Enter = screenshot.png]: " || goto MENU
if defined CUSTOM_OUT set "OUT_IMG=%CUSTOM_OUT%"
echo.
if /i "%DEV_MODE%"=="WIFI" (
  %PS% "%SCRIPTS%\dev_ctl.ps1" -Ip %ESP_IP% -Action screenshot -Out "%OUT_IMG%" -Token "%API_TOKEN%"
) else (
  %PS% "%SCRIPTS%\dev_ctl.ps1" -Port %COM_PORT% -Action screenshot -Out "%OUT_IMG%"
)
goto DONE_PAUSE

:DEV_TOKEN
echo.
echo Leyendo token API desde USB (%COM_PORT%)...
for /f "usebackq delims=" %%T in (`%PS% "%SCRIPTS%\dev_ctl.ps1" -Port %COM_PORT% -Action token`) do (
  set "API_TOKEN=%%T"
)
if defined API_TOKEN (
  set "METROSLASH_TOKEN=!API_TOKEN!"
  echo [OK] Token obtenido y guardado en esta sesion: !API_TOKEN!
) else (
  echo [!] No se pudo leer el token por USB.
)
goto DONE_PAUSE

:DEV_CMD
echo.
echo   Ejemplos:
echo     NAV home  ^|  NAV wifi  ^|  NAV ble  ^|  NAV sys  ^|  NAV ytm  ^|  NAV web
echo     OTA_CHECK ^|  LOCK      ^|  WAKE     ^|  UNLOCK   ^|  REBOOT   ^|  RECOVERY
echo.
set "RCMD="
set /p "RCMD=Comando a enviar (Enter para cancelar): " || goto MENU
if not defined RCMD goto MENU
echo.
if /i "%DEV_MODE%"=="WIFI" (
  %PS% "%SCRIPTS%\dev_ctl.ps1" -Ip %ESP_IP% -Action cmd -Arg "%RCMD%" -Token "%API_TOKEN%"
) else (
  %PS% "%SCRIPTS%\dev_ctl.ps1" -Port %COM_PORT% -Action cmd -Arg "%RCMD%"
)
goto DONE_PAUSE

:: ============================================================================
:: MICROSD, METRONET PRO Y FUENTES
:: ============================================================================
:PREP_SD
echo.
echo   1. Solo copiar archivos a MicroSD ya en FAT32 (-CopyOnly)
echo   2. Formatear MicroSD a MBR + FAT32 y copiar archivos (requiere Admin)
echo   0. Volver
echo.
set "SD_OPT="
set /p "SD_OPT=Elige modo MicroSD: " || goto MENU
if "%SD_OPT%"=="0" goto MENU
set "SD_DRV="
set /p "SD_DRV=Letra de unidad MicroSD (Enter = deteccion automatica): " || goto MENU
echo.
if "%SD_OPT%"=="1" (
  if defined SD_DRV (
    %PS% "%SCRIPTS%\prepare_sdcard.ps1" -DriveLetter %SD_DRV% -CopyOnly
  ) else (
    %PS% "%SCRIPTS%\prepare_sdcard.ps1" -CopyOnly
  )
) else if "%SD_OPT%"=="2" (
  if defined SD_DRV (
    %PS% "%SCRIPTS%\prepare_sdcard.ps1" -DriveLetter %SD_DRV%
  ) else (
    %PS% "%SCRIPTS%\prepare_sdcard.ps1"
  )
)
goto DONE_PAUSE

:START_PRO
echo.
set "NEW_PORT="
set /p "NEW_PORT=Puerto para MetroNet PRO [Enter = %PRO_PORT%]: " || goto MENU
if defined NEW_PORT set "PRO_PORT=%NEW_PORT%"
echo Abriendo MetroNet PRO en una nueva ventana (puerto %PRO_PORT%)...
start "MetroNet PRO Bridge :%PRO_PORT%" powershell.exe -NoExit -ExecutionPolicy Bypass -File "%SCRIPTS%\start_metronet_pro.ps1" -Port %PRO_PORT%
goto DONE_PAUSE

:GEN_FONTS
echo.
%PS% "%SCRIPTS%\gen_fonts.ps1"
goto DONE_PAUSE

:: ============================================================================
:: CONFIGURACION DE SESION
:: ============================================================================
:CFG_COM
echo.
echo Placas ESP32-S3 / USB-UART detectadas (Bluetooth omitido):
%PS% "%SCRIPTS%\detect_esp_port.ps1" -List
echo.
echo   Escribe AUTO para deteccion automatica, o un puerto (ej. COM6).
set "NEW_COM="
set /p "NEW_COM=Puerto COM [Enter = mantener %COM_PORT%]: " || goto MENU
if defined NEW_COM set "COM_PORT=%NEW_COM%"
goto MENU

:CFG_BAUD
echo.
echo   1. 460800 (Recomendado)
echo   2. 921600 (Rapido)
echo   3. 115200 (Seguro / cables largos)
echo.
set "B_OPT="
set /p "B_OPT=Selecciona velocidad: " || goto MENU
if "%B_OPT%"=="1" set "BAUD=460800"
if "%B_OPT%"=="2" set "BAUD=921600"
if "%B_OPT%"=="3" set "BAUD=115200"
goto MENU

:CFG_IP
echo.
echo   1. Modo USB (%COM_PORT%)
echo   2. Modo WI-FI (%ESP_IP%)
echo.
set "M_OPT="
set /p "M_OPT=Modo DevBridge [Enter = mantener %DEV_MODE%]: " || goto MENU
if "%M_OPT%"=="1" set "DEV_MODE=USB"
if "%M_OPT%"=="2" set "DEV_MODE=WIFI"
if /i "%DEV_MODE%"=="WIFI" (
  set "NEW_IP="
  set /p "NEW_IP=IP del ESP32-S3 [Enter = %ESP_IP%]: " || goto MENU
  if defined NEW_IP set "ESP_IP=!NEW_IP!"
  if not defined API_TOKEN (
    set "NEW_TOK="
    set /p "NEW_TOK=Token API (Enter para dejar vacio o leer luego con opcion 10): " || goto MENU
    if defined NEW_TOK set "API_TOKEN=!NEW_TOK!"
  )
)
goto MENU

:DONE_PAUSE
set "LAST_RC=%ERRORLEVEL%"
echo.
echo ----------------------------------------------------------------------------
echo Codigo de salida: %LAST_RC%
pause
goto MENU

:END
echo.
echo Saliendo de MetroSlashOS CMD...
endlocal
exit /b 0
