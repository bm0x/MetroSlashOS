#include "display_rgb.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_cpu.h"
#include "esp_idf_version.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_log.h"

static const char *TAG = "display_rgb";

typedef struct {
    display_strip_render_cb_t render_cb;
    void                     *user_ctx;
    esp_lcd_panel_handle_t    panel;
    SemaphoreHandle_t         done_sem;
    esp_err_t                 init_err;
} display_rgb_ctx_t;

static DRAM_ATTR display_rgb_ctx_t s_ctx = {0};
static DRAM_ATTR volatile uint32_t s_frame_count   = 0;
static DRAM_ATTR volatile uint32_t s_peak_cycles   = 0;
static DRAM_ATTR volatile uint32_t s_underrun_cnt  = 0;

static bool IRAM_ATTR rgb_on_bounce_empty_isr(esp_lcd_panel_handle_t panel,
                                              void *bounce_buf,
                                              int pos_px,
                                              int len_bytes,
                                              void *user_ctx)
{
    (void)panel;
    display_rgb_ctx_t *ctx = (display_rgb_ctx_t *)user_ctx;

    uint32_t t0 = esp_cpu_get_cycle_count();

    if (pos_px == 0) {
        s_frame_count++;
    }

    int y_start = pos_px / DISPLAY_RGB_H_RES;
    int lines   = (len_bytes / (int)sizeof(uint16_t)) / DISPLAY_RGB_H_RES;
    int y_end   = y_start + lines;
    if (y_end > DISPLAY_RGB_V_RES) {
        y_end = DISPLAY_RGB_V_RES;
    }

    gfx_strip_t strip = {
        .buf     = (uint16_t *)bounce_buf,
        .width   = DISPLAY_RGB_H_RES,
        .y_start = y_start,
        .y_end   = y_end,
    };

    if (ctx && ctx->render_cb) {
        ctx->render_cb(&strip, s_frame_count, ctx->user_ctx);
    } else {
        gfx_strip_clear(&strip, 0x0000);
    }

    uint32_t elapsed = esp_cpu_get_cycle_count() - t0;
    if (elapsed > s_peak_cycles) {
        s_peak_cycles = elapsed;
    }
    /* 16 lines @ 14 MHz PCLK = ~937 us (~224,880 CPU cycles @ 240 MHz) */
    if (elapsed > 224880U) {
        s_underrun_cnt++;
    }

    return false;
}

static void core1_display_init_task(void *arg)
{
    display_rgb_ctx_t *ctx = (display_rgb_ctx_t *)arg;

    esp_lcd_rgb_panel_config_t panel_cfg = {
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .timings = {
            .pclk_hz           = DISPLAY_RGB_PCLK_HZ,
            .h_res             = DISPLAY_RGB_H_RES,
            .v_res             = DISPLAY_RGB_V_RES,
            .hsync_pulse_width = 4,
            .hsync_back_porch  = 8,
            .hsync_front_porch = 8,
            .vsync_pulse_width = 4,
            .vsync_back_porch  = 8,
            .vsync_front_porch = 8,
            .flags = {
                .pclk_active_neg = 1,
            },
        },
        .data_width            = 16,
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0)
        .in_color_format       = LCD_COLOR_FMT_RGB565,
        .out_color_format      = LCD_COLOR_FMT_RGB565,
#else
        .bits_per_pixel        = 16,
#endif
        .num_fbs               = 0,
        .bounce_buffer_size_px = DISPLAY_RGB_BOUNCE_PX,
        .dma_burst_size        = 64,
        .hsync_gpio_num        = DISPLAY_RGB_GPIO_HSYNC,
        .vsync_gpio_num        = DISPLAY_RGB_GPIO_VSYNC,
        .de_gpio_num           = DISPLAY_RGB_GPIO_DE,
        .pclk_gpio_num         = DISPLAY_RGB_GPIO_PCLK,
        .disp_gpio_num         = DISPLAY_RGB_GPIO_DISP,
        .data_gpio_nums        = {
            14, 38, 18, 17, 10, /* B3..B7 (D0..D4) */
            39,  0, 45, 48, 47, 21, /* G2..G7 (D5..D10) */
             1,  2, 42, 41, 40, /* R3..R7 (D11..D15) */
        },
        .flags = {
            .no_fb = 1,
        },
    };

    esp_err_t err = esp_lcd_new_rgb_panel(&panel_cfg, &ctx->panel);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_lcd_new_rgb_panel failed: %s", esp_err_to_name(err));
        ctx->init_err = err;
        xSemaphoreGive(ctx->done_sem);
        vTaskDelete(NULL);
        return;
    }

    esp_lcd_rgb_panel_event_callbacks_t cbs = {
        .on_bounce_empty = rgb_on_bounce_empty_isr,
    };
    err = esp_lcd_rgb_panel_register_event_callbacks(ctx->panel, &cbs, ctx);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "register_event_callbacks failed: %s", esp_err_to_name(err));
        ctx->init_err = err;
        xSemaphoreGive(ctx->done_sem);
        vTaskDelete(NULL);
        return;
    }

    err = esp_lcd_panel_reset(ctx->panel);
    if (err == ESP_OK) {
        err = esp_lcd_panel_init(ctx->panel);
    }

    ctx->init_err = err;
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "RGB565 Zero-FB active on Core %d (800x480 @ %u MHz, bounce=%u lines in internal DMA SRAM)",
                 xPortGetCoreID(), (unsigned)(DISPLAY_RGB_PCLK_HZ / 1000000U), DISPLAY_RGB_BOUNCE_LINES);
    } else {
        ESP_LOGE(TAG, "esp_lcd_panel_init failed: %s", esp_err_to_name(err));
    }

    xSemaphoreGive(ctx->done_sem);
    vTaskDelete(NULL);
}

esp_err_t display_rgb_start_on_core1(display_strip_render_cb_t render_cb, void *user_ctx)
{
    s_ctx.render_cb = render_cb;
    s_ctx.user_ctx  = user_ctx;
    s_ctx.panel     = NULL;
    s_ctx.init_err  = ESP_FAIL;
    s_ctx.done_sem  = xSemaphoreCreateBinary();
    if (!s_ctx.done_sem) {
        return ESP_ERR_NO_MEM;
    }

    /* Strictly install LCD_CAM hardware peripheral & DMA ISR on Core 1 */
    BaseType_t ok = xTaskCreatePinnedToCore(core1_display_init_task,
                                            "rgb_init_c1",
                                            4096,
                                            &s_ctx,
                                            configMAX_PRIORITIES - 2,
                                            NULL,
                                            1);
    if (ok != pdPASS) {
        vSemaphoreDelete(s_ctx.done_sem);
        return ESP_ERR_NO_MEM;
    }

    xSemaphoreTake(s_ctx.done_sem, portMAX_DELAY);
    vSemaphoreDelete(s_ctx.done_sem);
    s_ctx.done_sem = NULL;
    return s_ctx.init_err;
}

uint32_t display_rgb_get_frame_count(void)
{
    return s_frame_count;
}

uint32_t display_rgb_get_peak_strip_cycles(void)
{
    return s_peak_cycles;
}

uint32_t display_rgb_get_underrun_count(void)
{
    return s_underrun_cnt;
}
