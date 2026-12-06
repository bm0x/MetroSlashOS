#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_partition.h"

#ifdef __cplusplus
extern "C" {
#endif

// ============================================================================
// METROSLASHOS LOW-LEVEL C BOOT GUARD & DISPLAY SAFETY MODULE (ZERO LVGL!)
// ============================================================================
// Pure-C ESP-IDF hardware safety layer shared by Recovery v2.5 and OS v2.2.4:
//  1. Exact RGB DMA bounce-buffer divisor validation (v_res % lines == 0)
//  2. Real ESP-IDF SHA-256 / segment image verification (esp_image_verify)
//  3. Hardware RTC-memory + NVS boot-loop counter (auto Safe-Mode 12MHz + A/B Rollback)
//  4. Hardware Task Watchdog (TWDT) arming and feeding
// ============================================================================

/**
 * Computes a mathematically valid RGB DMA bounce-buffer line count that is
 * ALWAYS an exact divisor of v_res (480) — prevents ESP_ERR_INVALID_ARG black-screen!
 */
int boot_guard_safe_bounce_lines(uint32_t pclk_hz, int v_res);

/**
 * Validates that an app partition (ota_0 / ota_1 / factory) contains a 100%
 * intact ESP32-S3 firmware image (magic, segments, checksum & SHA-256).
 */
bool boot_guard_verify_partition_image(const esp_partition_t* part);

/**
 * Called at the very start of OS setup() BEFORE Display/LVGL init.
 * Uses RTC_NOINIT fast memory + NVS to detect consecutive crash/boot-loops.
 * Returns true if Safe-Mode (12MHz / 30Hz) must be forced!
 */
bool boot_guard_os_begin(void);

/**
 * Arms the hardware Task Watchdog (TWDT) on the current FreeRTOS task.
 */
void boot_guard_arm_wdt(uint32_t timeout_ms);

/**
 * Feeds the hardware Task Watchdog.
 */
void boot_guard_feed_wdt(void);

/**
 * Called once the OS has run stably for >= 5s: cancels OTA rollback,
 * clears RTC/NVS fail counters, and marks the current slot permanently healthy.
 */
void boot_guard_os_confirm_healthy(void);

/**
 * Recovery helper: reads active slot (0=ota_0, 1=ota_1), enforces trial-boot
 * auto-rollback to prev_slot if a new OTA update failed to confirm healthy.
 * Returns 0 for ota_0 or 1 for ota_1.
 */
uint8_t boot_guard_recovery_resolve_slot(const esp_partition_t* ota0,
                                         const esp_partition_t* ota1,
                                         bool* out_did_rollback);

/**
 * Schedules a one-shot safe display clock trial (12/14/16/18 MHz) in NVS
 * WITHOUT modifying the permanently saved safe clock.
 */
void boot_guard_set_display_trial(uint8_t trial_mhz);

/**
 * Reads any pending one-shot display clock trial and IMMEDIATELY clears it
 * in NVS BEFORE RGB panel initialization. If the trial crashes or goes black,
 * the next reset automatically reverts to the last confirmed safe frequency!
 * Returns 0 if no trial is pending.
 */
uint8_t boot_guard_consume_display_trial(void);

#ifdef __cplusplus
}
#endif
