idf_component_register(
    SRCS "ms_boot.c"
    INCLUDE_DIRS "include"
    REQUIRES nvs_flash app_update esp_system espcoredump
)
