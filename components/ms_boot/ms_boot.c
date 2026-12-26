#include "ms_boot.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_core_dump.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "ms_boot";

#define MS_RTC_MAGIC_VALID      0x4D534F53UL /* "MSOS" */
#define MS_RTC_FLAG_RECOVERY    0x52454356UL /* "RECV" */
#define MS_RTC_FLAG_BOOT_FLASH  0x424F4F54UL /* "BOOT" */

typedef struct {
    uint32_t magic;
    uint32_t next_mode_flag;
    uint32_t fail_streak;
} ms_rtc_boot_t;

static RTC_NOINIT_ATTR ms_rtc_boot_t s_rtc;

/* DRAM-resident strings so Core 1 ISR can render boot diagnostics safely */
static DRAM_ATTR const char s_rst_poweron[]  = "POWERON";
static DRAM_ATTR const char s_rst_sw[]       = "SW_RESET";
static DRAM_ATTR const char s_rst_panic[]    = "PANIC";
static DRAM_ATTR const char s_rst_int_wdt[]  = "INT_WDT";
static DRAM_ATTR const char s_rst_task_wdt[] = "TASK_WDT";
static DRAM_ATTR const char s_rst_wdt[]      = "WDT";
static DRAM_ATTR const char s_rst_brownout[] = "BROWNOUT";
static DRAM_ATTR const char s_rst_unknown[]  = "OTHER";

static DRAM_ATTR const char s_rec_none[]     = "NORMAL";
static DRAM_ATTR const char s_rec_user[]     = "SOLICITADO POR USUARIO";
static DRAM_ATTR const char s_rec_touch[]    = "TOQUE AL ARRANCAR";
static DRAM_ATTR const char s_rec_loop[]     = "PROTECCION BOOT-LOOP";

const char * IRAM_ATTR ms_boot_reset_str(esp_reset_reason_t r)
{
    switch (r) {
        case ESP_RST_POWERON:  return s_rst_poweron;
        case ESP_RST_SW:       return s_rst_sw;
        case ESP_RST_PANIC:    return s_rst_panic;
        case ESP_RST_INT_WDT:  return s_rst_int_wdt;
        case ESP_RST_TASK_WDT: return s_rst_task_wdt;
        case ESP_RST_WDT:      return s_rst_wdt;
        case ESP_RST_BROWNOUT: return s_rst_brownout;
        default:               return s_rst_unknown;
    }
}

const char * IRAM_ATTR ms_boot_rec_reason_str(ms_recovery_reason_t r)
{
    switch (r) {
        case MS_REC_REASON_USER_REQ:   return s_rec_user;
        case MS_REC_REASON_TOUCH_HOLD: return s_rec_touch;
        case MS_REC_REASON_BOOT_LOOP:  return s_rec_loop;
        default:                       return s_rec_none;
    }
}

static esp_err_t init_nvs_safe(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS requires format (%s), erasing...", esp_err_to_name(err));
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    return err;
}

static void save_next_mode_nvs(uint8_t next_mode)
{
    nvs_handle_t h;
    if (nvs_open("ms_diag", NVS_READWRITE, &h) == ESP_OK) {
        (void)nvs_set_u8(h, "next_mode", next_mode);
        (void)nvs_commit(h);
        nvs_close(h);
    }
}

esp_err_t ms_boot_init(bool touch_held_at_boot, ms_boot_info_t *out_info)
{
    esp_reset_reason_t rst = esp_reset_reason();
    bool is_cold = (rst == ESP_RST_POWERON || rst == ESP_RST_EXT);
    bool is_crash = (rst == ESP_RST_PANIC || rst == ESP_RST_INT_WDT ||
                     rst == ESP_RST_TASK_WDT || rst == ESP_RST_WDT ||
                     rst == ESP_RST_BROWNOUT);

    if (is_cold || s_rtc.magic != MS_RTC_MAGIC_VALID) {
        s_rtc.magic          = MS_RTC_MAGIC_VALID;
        s_rtc.next_mode_flag = 0;
        s_rtc.fail_streak    = 0;
    }

    esp_err_t nvs_err = init_nvs_safe();
    uint32_t boots = 0, crashes = 0;
    uint8_t nvs_next_mode = 0;
    if (nvs_err == ESP_OK) {
        nvs_handle_t h;
        if (nvs_open("ms_diag", NVS_READWRITE, &h) == ESP_OK) {
            (void)nvs_get_u32(h, "boots", &boots);
            (void)nvs_get_u32(h, "crashes", &crashes);
            if (nvs_get_u8(h, "next_mode", &nvs_next_mode) == ESP_OK && nvs_next_mode != 0) {
                /* One-shot boot target: clear immediately so subsequent cold boots go normal */
                (void)nvs_set_u8(h, "next_mode", 0);
            }
            boots++;
            if (is_crash) {
                crashes++;
                (void)nvs_set_u32(h, "crashes", crashes);
            }
            (void)nvs_set_u32(h, "boots", boots);
            (void)nvs_commit(h);
            nvs_close(h);
        }
    }

    ms_boot_mode_t mode = MS_BOOT_MODE_NORMAL;
    ms_recovery_reason_t rec_reason = MS_REC_REASON_NONE;

    if (nvs_next_mode == (uint8_t)MS_BOOT_MODE_BOOT_FLASH ||
        s_rtc.next_mode_flag == MS_RTC_FLAG_BOOT_FLASH) {
        s_rtc.next_mode_flag = 0;
        mode = MS_BOOT_MODE_BOOT_FLASH;
        rec_reason = MS_REC_REASON_USER_REQ;
    } else if (nvs_next_mode == (uint8_t)MS_BOOT_MODE_RECOVERY ||
               s_rtc.next_mode_flag == MS_RTC_FLAG_RECOVERY) {
        s_rtc.next_mode_flag = 0;
        mode = MS_BOOT_MODE_RECOVERY;
        rec_reason = MS_REC_REASON_USER_REQ;
    } else if (touch_held_at_boot) {
        mode = MS_BOOT_MODE_RECOVERY;
        rec_reason = MS_REC_REASON_TOUCH_HOLD;
    } else if (is_crash && s_rtc.fail_streak >= 3) {
        mode = MS_BOOT_MODE_RECOVERY;
        rec_reason = MS_REC_REASON_BOOT_LOOP;
        s_rtc.fail_streak = 0;
    }

    /* Arm fail streak while booting normal mode (cleared once healthy) */
    if (mode == MS_BOOT_MODE_NORMAL) {
        s_rtc.fail_streak++;
    } else {
        s_rtc.fail_streak = 0;
    }

    const esp_partition_t *running = esp_ota_get_running_partition();

    if (out_info) {
        memset(out_info, 0, sizeof(*out_info));
        out_info->mode         = mode;
        out_info->rec_reason   = rec_reason;
        out_info->reset_reason = rst;
        out_info->boot_count   = boots;
        out_info->crash_count  = crashes;
        out_info->fail_streak  = s_rtc.fail_streak;
        snprintf(out_info->slot_label, sizeof(out_info->slot_label), "%s",
                 running ? running->label : "app");
    }

    const char *mstr = (mode == MS_BOOT_MODE_RECOVERY) ? "RECOVERY" :
                       ((mode == MS_BOOT_MODE_BOOT_FLASH) ? "BOOT_FLASH" : "NORMAL");
    ESP_LOGI(TAG, "Boot #%lu | Mode=%s (%s) | Reset=%s | Crashes=%lu | Slot=%s",
             (unsigned long)boots,
             mstr,
             ms_boot_rec_reason_str(rec_reason),
             ms_boot_reset_str(rst),
             (unsigned long)crashes,
             running ? running->label : "app");
    return ESP_OK;
}

void ms_boot_confirm_healthy(void)
{
    s_rtc.fail_streak = 0;
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (running && running->subtype != ESP_PARTITION_SUBTYPE_APP_FACTORY) {
        esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "Boot confirmed healthy (fail_streak=0, OTA rollback disarmed)");
        }
    } else {
        ESP_LOGI(TAG, "Boot confirmed healthy (fail_streak=0, factory slot)");
    }
}

void ms_boot_reboot_to_recovery(void)
{
    s_rtc.magic          = MS_RTC_MAGIC_VALID;
    s_rtc.next_mode_flag = MS_RTC_FLAG_RECOVERY;
    s_rtc.fail_streak    = 0;
    save_next_mode_nvs((uint8_t)MS_BOOT_MODE_RECOVERY);
    ESP_LOGW(TAG, "Rebooting into Recovery Pro mode...");
    esp_restart();
}

void ms_boot_reboot_to_boot_flash(void)
{
    s_rtc.magic          = MS_RTC_MAGIC_VALID;
    s_rtc.next_mode_flag = MS_RTC_FLAG_BOOT_FLASH;
    s_rtc.fail_streak    = 0;
    save_next_mode_nvs((uint8_t)MS_BOOT_MODE_BOOT_FLASH);
    ESP_LOGW(TAG, "Rebooting into Modo Boot / Flash...");
    esp_restart();
}

void ms_boot_reboot_normal(void)
{
    s_rtc.magic          = MS_RTC_MAGIC_VALID;
    s_rtc.next_mode_flag = 0;
    s_rtc.fail_streak    = 0;
    save_next_mode_nvs((uint8_t)MS_BOOT_MODE_NORMAL);
    ESP_LOGI(TAG, "Rebooting into Normal OS mode...");
    esp_restart();
}

esp_err_t ms_boot_wipe_nvs(void)
{
    ESP_LOGW(TAG, "Recovery: erasing NVS partition...");
    esp_err_t err = nvs_flash_erase();
    if (err == ESP_OK) {
        err = nvs_flash_init();
    }
    return err;
}

esp_err_t ms_boot_wipe_nvs_wifi(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open("ms_wifi", NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_erase_all(h);
        (void)nvs_commit(h);
        nvs_close(h);
    }
    return err;
}

void ms_boot_get_coredump_summary(char *out, size_t out_sz)
{
    if (!out || out_sz == 0) return;
    if (esp_core_dump_image_check() != ESP_OK) {
        snprintf(out, out_sz, "%s", "CORE DUMP: SIN CRASHES");
        return;
    }
    esp_core_dump_summary_t *sum = calloc(1, sizeof(esp_core_dump_summary_t));
    if (!sum) {
        snprintf(out, out_sz, "%s", "CORE DUMP PRESENTE EN FLASH");
        return;
    }
    if (esp_core_dump_get_summary(sum) == ESP_OK) {
        snprintf(out, out_sz, "CRASH %.12s PC:0x%08lX",
                 sum->exc_task[0] ? sum->exc_task : "TASK",
                 (unsigned long)sum->exc_pc);
    } else {
        snprintf(out, out_sz, "%s", "CORE DUMP: SIN CRASHES");
    }
    free(sum);
}

esp_err_t ms_boot_try_ota_rollback(void)
{
    esp_err_t err = esp_ota_mark_app_invalid_rollback_and_reboot();
    if (err != ESP_OK) {
        const esp_partition_t *next = esp_ota_get_next_update_partition(NULL);
        if (next) {
            esp_app_desc_t desc;
            if (esp_ota_get_partition_description(next, &desc) == ESP_OK) {
                err = esp_ota_set_boot_partition(next);
                if (err == ESP_OK) {
                    ESP_LOGW(TAG, "Switching boot slot to %s (%s)...", next->label, desc.version);
                    esp_restart();
                }
            }
        }
    }
    return err;
}
