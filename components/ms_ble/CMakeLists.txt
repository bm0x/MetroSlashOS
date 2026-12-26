idf_component_register(
    SRCS "ms_ble.c"
    INCLUDE_DIRS "include"
    REQUIRES ble_scanner nvs_flash freertos
)
