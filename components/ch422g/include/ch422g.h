#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/i2c_master.h"
#include "driver/gpio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* CH422G 7-bit I2C addresses (function-addressed device) */
#define CH422G_I2C_ADDR_MODE  0x24
#define CH422G_I2C_ADDR_OUT   0x38

/* Mode register bits (0x24): IO_OE = 1 enables push-pull outputs on EXIO0..EXIO7 */
#define CH422G_MODE_IO_OE     0x01

/* Waveshare ESP32-S3-Touch-LCD-7 EXIO bit assignments */
#define CH422G_PIN_TP_RST     (1U << 1) /* EXIO1: GT911 Touch Reset (active low) */
#define CH422G_PIN_LCD_BL     (1U << 2) /* EXIO2: LCD Backlight (1 = ON) */
#define CH422G_PIN_LCD_RST    (1U << 3) /* EXIO3: LCD Reset (active low) */
#define CH422G_PIN_SD_CS      (1U << 4) /* EXIO4: MicroSD CS (active low, keep 1 idle) */

typedef struct ch422g_dev_s *ch422g_handle_t;

esp_err_t ch422g_init(i2c_master_bus_handle_t bus, uint32_t scl_speed_hz, ch422g_handle_t *ret_handle);
esp_err_t ch422g_write_exio(ch422g_handle_t handle, uint8_t mask);
esp_err_t ch422g_set_pin(ch422g_handle_t handle, uint8_t pin_mask, bool level);
esp_err_t ch422g_set_backlight(ch422g_handle_t handle, bool on);

/**
 * @brief Executes the deterministic Waveshare 7" reset sequence:
 *        holds tp_int_gpio LOW while pulsing TP_RST (EXIO1) and LCD_RST (EXIO3)
 *        so GT911 latches I2C address 0x5D, and turns LCD_BL (EXIO2) ON.
 */
esp_err_t ch422g_reset_lcd_and_touch(ch422g_handle_t handle, gpio_num_t tp_int_gpio);

#ifdef __cplusplus
}
#endif
