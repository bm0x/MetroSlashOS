idf_component_register(
    SRCS "ms_shell.c" "ms_shell_apps.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_timer gfx_core display_rgb ms_boot ms_wifi ms_ble ms_ota_web ms_notes ms_sdcard
)
