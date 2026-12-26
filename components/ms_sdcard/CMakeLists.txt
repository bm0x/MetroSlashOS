idf_component_register(
    SRCS "ms_sdcard.c"
    INCLUDE_DIRS "include"
    REQUIRES fatfs sdmmc esp_driver_spi esp_driver_sdspi app_update ch422g
)
