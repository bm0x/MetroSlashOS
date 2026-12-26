idf_component_register(
    SRCS "app_main.c"
    INCLUDE_DIRS "."
    REQUIRES esp_driver_i2c esp_driver_gpio esp_driver_tsens esp_timer freertos ch422g gt911 gfx_core display_rgb ms_boot ms_wifi ms_ble ms_ota_web ms_notes ms_sdcard ms_shell
)
