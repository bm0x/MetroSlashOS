#include "gt911.h"

#include <stdlib.h>
#include <string.h>
#include "esp_check.h"
#include "esp_log.h"

static const char *TAG = "gt911";

#define GT911_REG_PRODUCT_ID   0x8140
#define GT911_REG_STATUS       0x814E
#define GT911_REG_POINT1       0x8150
#define GT911_I2C_TIMEOUT_MS   50

struct gt911_dev_s {
    i2c_master_dev_handle_t i2c_dev;
    gpio_num_t int_gpio;
    uint16_t max_x;
    uint16_t max_y;
    TaskHandle_t notify_task;
};

static void IRAM_ATTR gt911_int_isr(void *arg)
{
    struct gt911_dev_s *dev = (struct gt911_dev_s *)arg;
    BaseType_t hp_woken = pdFALSE;
    if (dev && dev->notify_task) {
        vTaskNotifyGiveFromISR(dev->notify_task, &hp_woken);
        if (hp_woken == pdTRUE) {
            portYIELD_FROM_ISR();
        }
    }
}

static esp_err_t gt911_read_reg(i2c_master_dev_handle_t dev, uint16_t reg, uint8_t *buf, size_t len)
{
    uint8_t addr[2] = { (uint8_t)(reg >> 8), (uint8_t)(reg & 0xFF) };
    return i2c_master_transmit_receive(dev, addr, sizeof(addr), buf, len, GT911_I2C_TIMEOUT_MS);
}

static esp_err_t gt911_write_reg_u8(i2c_master_dev_handle_t dev, uint16_t reg, uint8_t val)
{
    uint8_t pkt[3] = { (uint8_t)(reg >> 8), (uint8_t)(reg & 0xFF), val };
    return i2c_master_transmit(dev, pkt, sizeof(pkt), GT911_I2C_TIMEOUT_MS);
}

esp_err_t gt911_init(i2c_master_bus_handle_t bus, uint32_t scl_speed_hz,
                     gpio_num_t int_gpio, uint16_t max_x, uint16_t max_y,
                     gt911_handle_t *ret_handle)
{
    ESP_RETURN_ON_FALSE(bus && ret_handle, ESP_ERR_INVALID_ARG, TAG, "invalid args");

    struct gt911_dev_s *dev = calloc(1, sizeof(struct gt911_dev_s));
    ESP_RETURN_ON_FALSE(dev, ESP_ERR_NO_MEM, TAG, "no mem");

    dev->int_gpio = int_gpio;
    dev->max_x    = max_x;
    dev->max_y    = max_y;

    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = GT911_I2C_ADDR_DEFAULT,
        .scl_speed_hz    = scl_speed_hz,
    };

    esp_err_t err = i2c_master_bus_add_device(bus, &cfg, &dev->i2c_dev);
    if (err != ESP_OK) {
        free(dev);
        return err;
    }

    uint8_t pid[4] = {0};
    err = gt911_read_reg(dev->i2c_dev, GT911_REG_PRODUCT_ID, pid, sizeof(pid));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "GT911 not responding at 0x%02X: %s", GT911_I2C_ADDR_DEFAULT, esp_err_to_name(err));
        i2c_master_bus_rm_device(dev->i2c_dev);
        free(dev);
        return err;
    }

    /* Clear any stale status flag from boot */
    (void)gt911_write_reg_u8(dev->i2c_dev, GT911_REG_STATUS, 0x00);

    ESP_LOGI(TAG, "GT911 ready at 0x%02X (Product ID: %.4s)", GT911_I2C_ADDR_DEFAULT, (const char *)pid);
    *ret_handle = dev;
    return ESP_OK;
}

esp_err_t gt911_attach_notify_task(gt911_handle_t handle, TaskHandle_t task_to_notify)
{
    ESP_RETURN_ON_FALSE(handle, ESP_ERR_INVALID_ARG, TAG, "null handle");
    handle->notify_task = task_to_notify;

    if (handle->int_gpio == GPIO_NUM_NC) {
        return ESP_OK;
    }

    gpio_config_t io_cfg = {
        .pin_bit_mask = (1ULL << handle->int_gpio),
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_NEGEDGE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&io_cfg), TAG, "int gpio config failed");

    esp_err_t err = gpio_install_isr_service(0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }
    ESP_RETURN_ON_ERROR(gpio_isr_handler_add(handle->int_gpio, gt911_int_isr, handle),
                        TAG, "int isr add failed");
    return ESP_OK;
}

esp_err_t gt911_read(gt911_handle_t handle, gt911_touch_data_t *out_data, bool *out_updated)
{
    ESP_RETURN_ON_FALSE(handle && out_data, ESP_ERR_INVALID_ARG, TAG, "invalid args");
    if (out_updated) {
        *out_updated = false;
    }

    uint8_t status = 0;
    ESP_RETURN_ON_ERROR(gt911_read_reg(handle->i2c_dev, GT911_REG_STATUS, &status, 1),
                        TAG, "read status failed");

    /* Bit 7 indicates buffer status ready */
    if ((status & 0x80U) == 0) {
        return ESP_OK;
    }

    uint8_t points = status & 0x0FU;
    if (points > 0 && points <= 5) {
        uint8_t raw[4] = {0};
        esp_err_t err = gt911_read_reg(handle->i2c_dev, GT911_REG_POINT1, raw, sizeof(raw));
        (void)gt911_write_reg_u8(handle->i2c_dev, GT911_REG_STATUS, 0x00);
        ESP_RETURN_ON_ERROR(err, TAG, "read point1 failed");

        uint16_t x = (uint16_t)raw[0] | ((uint16_t)raw[1] << 8);
        uint16_t y = (uint16_t)raw[2] | ((uint16_t)raw[3] << 8);
        if (x >= handle->max_x) x = handle->max_x - 1;
        if (y >= handle->max_y) y = handle->max_y - 1;

        out_data->pressed = true;
        out_data->x       = x;
        out_data->y       = y;
        out_data->points  = points;
    } else {
        (void)gt911_write_reg_u8(handle->i2c_dev, GT911_REG_STATUS, 0x00);
        out_data->pressed = false;
        out_data->points  = 0;
    }

    if (out_updated) {
        *out_updated = true;
    }
    return ESP_OK;
}
