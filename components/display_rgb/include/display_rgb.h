#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "gfx_core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DISPLAY_RGB_H_RES             800
#define DISPLAY_RGB_V_RES             480
#define DISPLAY_RGB_BOUNCE_LINES      16
#define DISPLAY_RGB_BOUNCE_PX         (DISPLAY_RGB_H_RES * DISPLAY_RGB_BOUNCE_LINES)
#define DISPLAY_RGB_PCLK_HZ           (14 * 1000 * 1000)

/* Waveshare ESP32-S3-Touch-LCD-7 RGB565 Control GPIOs */
#define DISPLAY_RGB_GPIO_PCLK         7
#define DISPLAY_RGB_GPIO_VSYNC        3
#define DISPLAY_RGB_GPIO_HSYNC        46
#define DISPLAY_RGB_GPIO_DE           5
#define DISPLAY_RGB_GPIO_DISP         GPIO_NUM_NC

/**
 * @brief Strip render callback executed directly inside on_bounce_empty (Core 1 ISR).
 *        MUST be marked IRAM_ATTR and read ONLY DRAM-resident data.
 */
typedef void (*display_strip_render_cb_t)(const gfx_strip_t *strip, uint32_t frame_count, void *user_ctx);

/**
 * @brief Initializes the 800x480 RGB565 LCD panel in Zero-Framebuffer mode (flags.no_fb = 1)
 *        with dual 16-line bounce buffers in internal DMA SRAM.
 *        Automatically pins hardware initialization & LCD_CAM DMA ISR to Core 1.
 */
esp_err_t display_rgb_start_on_core1(display_strip_render_cb_t render_cb, void *user_ctx);

/**
 * @brief Returns total completed frames (updated from Core 1 ISR).
 */
uint32_t display_rgb_get_frame_count(void);

/**
 * @brief Returns peak strip render duration in CPU cycles (for underrun headroom telemetry).
 */
uint32_t display_rgb_get_peak_strip_cycles(void);

/**
 * @brief Returns count of strip deadline overruns / FIFO underrun events (Core 1 ISR).
 */
uint32_t display_rgb_get_underrun_count(void);

#ifdef __cplusplus
}
#endif
