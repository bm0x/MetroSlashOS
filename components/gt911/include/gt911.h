#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/i2c_master.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GT911_I2C_ADDR_DEFAULT  0x5D

typedef struct {
    bool     pressed;
    uint16_t x;
    uint16_t y;
    uint8_t  points;
} gt911_touch_data_t;

typedef struct gt911_dev_s *gt911_handle_t;

esp_err_t gt911_init(i2c_master_bus_handle_t bus, uint32_t scl_speed_hz,
                     gpio_num_t int_gpio, uint16_t max_x, uint16_t max_y,
                     gt911_handle_t *ret_handle);

/**
 * @brief Binds GPIO 4 falling-edge ISR to notify a Core-0 FreeRTOS task.
 */
esp_err_t gt911_attach_notify_task(gt911_handle_t handle, TaskHandle_t task_to_notify);

/**
 * @brief Reads register 0x814E (status) and 0x8150 (X/Y) and clears status flag.
 *        Returns true when new touch status was latched by the controller.
 */
esp_err_t gt911_read(gt911_handle_t handle, gt911_touch_data_t *out_data, bool *out_updated);

#ifdef __cplusplus
}
#endif
