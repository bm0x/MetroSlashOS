idf_component_register(
    SRCS "display_rgb.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_lcd esp_driver_gpio freertos gfx_core
)
