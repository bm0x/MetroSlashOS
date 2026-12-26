#include "ch422g.h"

#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_check.h"
#include "esp_log.h"

static const char *TAG = "ch422g";

#define CH422G_I2C_TIMEOUT_MS 100

struct ch422g_dev_s {
    i2c_master_dev_handle_t dev_mode;
    i2c_master_dev_handle_t dev_out;
    SemaphoreHandle_t lock;
    uint8_t exio_shadow;
};

static esp_err_t ch422g_write_raw(i2c_master_dev_handle_t dev, uint8_t val)
{
    return i2c_master_transmit(dev, &val, 1, CH422G_I2C_TIMEOUT_MS);
}

esp_err_t ch422g_init(i2c_master_bus_handle_t bus, uint32_t scl_speed_hz, ch422g_handle_t *ret_handle)
{
    ESP_RETURN_ON_FALSE(bus && ret_handle, ESP_ERR_INVALID_ARG, TAG, "invalid args");

    struct ch422g_dev_s *dev = calloc(1, sizeof(struct ch422g_dev_s));
    ESP_RETURN_ON_FALSE(dev, ESP_ERR_NO_MEM, TAG, "no mem");

    dev->lock = xSemaphoreCreateMutex();
    if (!dev->lock) {
        free(dev);
        return ESP_ERR_NO_MEM;
    }

    i2c_device_config_t cfg_mode = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = CH422G_I2C_ADDR_MODE,
        .scl_speed_hz    = scl_speed_hz,
    };
    i2c_device_config_t cfg_out = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = CH422G_I2C_ADDR_OUT,
        .scl_speed_hz    = scl_speed_hz,
    };

    esp_err_t err = i2c_master_bus_add_device(bus, &cfg_mode, &dev->dev_mode);
    if (err != ESP_OK) {
        goto fail;
    }
    err = i2c_master_bus_add_device(bus, &cfg_out, &dev->dev_out);
    if (err != ESP_OK) {
        goto fail;
    }

    /* Enable push-pull outputs on IO0..IO7 */
    err = ch422g_write_raw(dev->dev_mode, CH422G_MODE_IO_OE);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to write mode register 0x24: %s", esp_err_to_name(err));
        goto fail;
    }

    /* Safe idle state: SD_CS=1, resets low until explicit reset pulse */
    dev->exio_shadow = CH422G_PIN_SD_CS;
    err = ch422g_write_raw(dev->dev_out, dev->exio_shadow);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to write EXIO register 0x38: %s", esp_err_to_name(err));
        goto fail;
    }

    ESP_LOGI(TAG, "CH422G initialized (mode=0x%02X, out=0x%02X)", CH422G_I2C_ADDR_MODE, CH422G_I2C_ADDR_OUT);
    *ret_handle = dev;
    return ESP_OK;

fail:
    if (dev->dev_out)  i2c_master_bus_rm_device(dev->dev_out);
    if (dev->dev_mode) i2c_master_bus_rm_device(dev->dev_mode);
    if (dev->lock)     vSemaphoreDelete(dev->lock);
    free(dev);
    return err;
}

esp_err_t ch422g_write_exio(ch422g_handle_t handle, uint8_t mask)
{
    ESP_RETURN_ON_FALSE(handle, ESP_ERR_INVALID_ARG, TAG, "null handle");
    xSemaphoreTake(handle->lock, portMAX_DELAY);
    handle->exio_shadow = mask;
    esp_err_t err = ch422g_write_raw(handle->dev_out, handle->exio_shadow);
    xSemaphoreGive(handle->lock);
    return err;
}

esp_err_t ch422g_set_pin(ch422g_handle_t handle, uint8_t pin_mask, bool level)
{
    ESP_RETURN_ON_FALSE(handle, ESP_ERR_INVALID_ARG, TAG, "null handle");
    xSemaphoreTake(handle->lock, portMAX_DELAY);
    if (level) {
        handle->exio_shadow |= pin_mask;
    } else {
        handle->exio_shadow &= (uint8_t)(~pin_mask);
    }
    esp_err_t err = ch422g_write_raw(handle->dev_out, handle->exio_shadow);
    xSemaphoreGive(handle->lock);
    return err;
}

esp_err_t ch422g_set_backlight(ch422g_handle_t handle, bool on)
{
    return ch422g_set_pin(handle, CH422G_PIN_LCD_BL, on);
}

esp_err_t ch422g_reset_lcd_and_touch(ch422g_handle_t handle, gpio_num_t tp_int_gpio)
{
    ESP_RETURN_ON_FALSE(handle, ESP_ERR_INVALID_ARG, TAG, "null handle");

    /* 1. Drive TP_INT (GPIO 4) LOW so GT911 selects I2C address 0x5D on RST rising edge */
    if (tp_int_gpio != GPIO_NUM_NC) {
        gpio_config_t io_out = {
            .pin_bit_mask = (1ULL << tp_int_gpio),
            .mode         = GPIO_MODE_OUTPUT,
            .pull_up_en   = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type    = GPIO_INTR_DISABLE,
        };
        ESP_RETURN_ON_ERROR(gpio_config(&io_out), TAG, "tp_int output config failed");
        gpio_set_level(tp_int_gpio, 0);
    }

    /* 2. Assert TP_RST=0 and LCD_RST=0 (keep SD_CS=1, LCD_BL=0 during reset) */
    ESP_RETURN_ON_ERROR(ch422g_write_exio(handle, CH422G_PIN_SD_CS), TAG, "reset low failed");
    vTaskDelay(pdMS_TO_TICKS(20));

    /* 3. Release TP_RST=1, LCD_RST=1 while TP_INT is LOW; keep LCD_BL=0 until Core 1 renders first clean frame */
    uint8_t active = CH422G_PIN_TP_RST | CH422G_PIN_LCD_RST | CH422G_PIN_SD_CS;
    ESP_RETURN_ON_ERROR(ch422g_write_exio(handle, active), TAG, "reset high failed");
    vTaskDelay(pdMS_TO_TICKS(60));

    /* 4. Release TP_INT cleanly (reset pin ownership so GT911 driver attaches with zero warnings) */
    if (tp_int_gpio != GPIO_NUM_NC) {
        gpio_reset_pin(tp_int_gpio);
    }

    /* 5. Allow GT911 internal firmware to settle before first I2C transaction */
    vTaskDelay(pdMS_TO_TICKS(50));
    ESP_LOGI(TAG, "LCD & GT911 reset complete (EXIO=0x%02X, LCD_BL=OFF pre-DMA, GT911 addr=0x5D)", active);
    return ESP_OK;
}
