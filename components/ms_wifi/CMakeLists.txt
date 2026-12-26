idf_component_register(
    SRCS "ms_wifi.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_wifi esp_netif esp_event esp_http_client nvs_flash lwip freertos
)
