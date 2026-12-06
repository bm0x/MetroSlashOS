#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"

#ifdef __cplusplus
extern "C" {
#endif

// ============================================================================
// METROSLASHOS v2.6.0 — PURE-C 4-LEVEL HARDWARE DOMAIN ISOLATOR (ZERO LVGL!)
// ============================================================================
//  Level 0: Bootloader & Factory Recovery immutable during normal OS execution
//           (SHA-256 partition verify + A/B rollback via boot_guard.c)
//  Level 1: Visual & Touch Domain pinned strictly to Core 1 (Priority 4)
//           with Dynamic PCLK Bus-Calm Shield + Hardware DMA Self-Healing
//  Level 2: Wi-Fi & BLE Radio Domain isolated strictly on Core 0 (Priority 1)
//           with Radio Coexistence Mutual Exclusion (never scan Wi-Fi + BLE together)
//  Level 3: Deferred Flash/NVS Storage Domain executed on Core 0 inside a
//           VSYNC-synced Bus-Calm window + automatic esp_lcd_rgb_panel_restart()
// ============================================================================

typedef struct {
  uint32_t nominal_pclk_hz;
  uint32_t active_pclk_hz;
  uint32_t calm_activations;
  uint32_t dma_resyncs;
  uint32_t shielded_nvs_writes;
  bool     calm_active;
} sys_iso_stats_t;

/**
 * Initializes the hardware isolator mutexes and binds the RGB LCD panel handle.
 */
void sys_iso_init(esp_lcd_panel_handle_t panel, uint32_t nominal_pclk_hz);

/**
 * Detaches the panel handle before clean display teardown (OTA / Shutdown).
 */
void sys_iso_detach_panel(void);

/**
 * Elevates the calling Visual/Touch Core 1 task to high priority (4) so UI
 * frame pacing is strictly isolated from Core 0 Radio/Storage tasks.
 */
void sys_iso_pin_visual_core1(void);

/**
 * Ref-counted PSRAM Bus-Calm Shield: cleanly throttles RGB PCLK to 10 MHz on
 * the next VSYNC during heavy Wi-Fi/BLE scans, TLS bursts, or Flash writes,
 * freeing ~80% extra Octal PSRAM DMA headroom to eliminate horizontal glitches!
 */
void sys_iso_acquire_bus_calm(void);

/**
 * Releases a Bus-Calm reference; when count returns to 0, re-locks RGB DMA
 * alignment via esp_lcd_rgb_panel_restart() and restores nominal PCLK cleanly.
 */
void sys_iso_release_bus_calm(void);

/**
 * Acquires the global Flash/NVS serialization mutex + Bus-Calm Shield before
 * writing to NVS or SPI Flash (eliminates cache-disable RGB FIFO underruns!).
 */
void sys_iso_flash_begin(void);

/**
 * Finishes a shielded Flash/NVS write, forces an immediate hardware VSYNC DMA
 * alignment resync (esp_lcd_rgb_panel_restart), and releases the Bus-Calm Shield.
 */
void sys_iso_flash_end(void);

/**
 * Forces a zero-flicker hardware RGB DMA re-alignment on the next VSYNC.
 */
void sys_iso_resync_display(void);

/**
 * Returns live low-level isolation statistics for DevBridge & System Settings.
 */
void sys_iso_get_stats(sys_iso_stats_t* out);

#ifdef __cplusplus
}
#endif
