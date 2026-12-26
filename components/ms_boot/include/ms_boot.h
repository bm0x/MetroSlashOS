#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MS_BOOT_MODE_NORMAL     = 0,
    MS_BOOT_MODE_RECOVERY   = 1,
    MS_BOOT_MODE_BOOT_FLASH = 2,
} ms_boot_mode_t;

typedef enum {
    MS_REC_REASON_NONE        = 0,
    MS_REC_REASON_USER_REQ    = 1,
    MS_REC_REASON_TOUCH_HOLD  = 2,
    MS_REC_REASON_BOOT_LOOP   = 3,
} ms_recovery_reason_t;

typedef struct {
    ms_boot_mode_t       mode;
    ms_recovery_reason_t rec_reason;
    esp_reset_reason_t   reset_reason;
    uint32_t             boot_count;
    uint32_t             crash_count;
    uint32_t             fail_streak;
    char                 slot_label[20];
} ms_boot_info_t;

/**
 * @brief Initializes NVS + RTC boot guard and selects NORMAL vs RECOVERY mode.
 *        Pass touch_held_at_boot = true if user held screen during early boot.
 */
esp_err_t ms_boot_init(bool touch_held_at_boot, ms_boot_info_t *out_info);

/**
 * @brief Marks current boot healthy (clears fail_streak and cancels OTA rollback).
 */
void ms_boot_confirm_healthy(void);

/**
 * @brief Reboots into Recovery Pro mode (persisted in NVS + RTC).
 */
void ms_boot_reboot_to_recovery(void);

/**
 * @brief Reboots into interactive Modo Boot / Flash mode (persisted in NVS + RTC).
 */
void ms_boot_reboot_to_boot_flash(void);

/**
 * @brief Clears Recovery/Boot flags and reboots into Normal OS mode.
 */
void ms_boot_reboot_normal(void);

/**
 * @brief Erases and reinitializes NVS partition (safe recovery repair action).
 */
esp_err_t ms_boot_wipe_nvs(void);

/**
 * @brief Selectively erases only Wi-Fi credentials in NVS (preserves BLE DB & counters).
 */
esp_err_t ms_boot_wipe_nvs_wifi(void);

/**
 * @brief Reads real ELF Core Dump summary from Flash partition into `out`.
 */
void ms_boot_get_coredump_summary(char *out, size_t out_sz);

/**
 * @brief Attempts OTA rollback or slot switch to the alternate partition.
 */
esp_err_t ms_boot_try_ota_rollback(void);

/**
 * @brief Returns a DRAM-resident human-readable reset reason string (IRAM-safe).
 */
const char *ms_boot_reset_str(esp_reset_reason_t r);

/**
 * @brief Returns a DRAM-resident recovery reason string (IRAM-safe).
 */
const char *ms_boot_rec_reason_str(ms_recovery_reason_t r);

#ifdef __cplusplus
}
#endif
