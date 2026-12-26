idf_component_register(
    SRCS "ms_ota_web.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_server app_update esp_wifi esp_netif freertos
)
