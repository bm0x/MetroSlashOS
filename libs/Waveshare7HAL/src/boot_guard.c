#include "boot_guard.h"
#include "esp_image_format.h"
#include "esp_ota_ops.h"
#include "esp_task_wdt.h"
#include "esp_system.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "esp_attr.h"

#define BG_RTC_MAGIC 0x4D534247U /* "MSBG" */

// Survives soft resets, WDT resets, and panics WITHOUT touching Flash!
typedef struct {
  uint32_t magic;
  uint32_t boot_fails;
} bg_rtc_state_t;

static RTC_NOINIT_ATTR bg_rtc_state_t s_rtcState;

static void ensure_rtc_init(void) {
  esp_reset_reason_t reason = esp_reset_reason();
  if (s_rtcState.magic != BG_RTC_MAGIC || reason == ESP_RST_POWERON) {
    s_rtcState.magic = BG_RTC_MAGIC;
    s_rtcState.boot_fails = 0;
  }
}

int boot_guard_safe_bounce_lines(uint32_t pclk_hz, int v_res) {
  if (v_res <= 0) return 10;
  // 12 lines at 14-18MHz (480/12=40 exact divisor!) saves +12.8 KB contiguous internal SRAM
  // vs 16 lines (38.4 KB vs 51.2 KB) while staying rock-solid for Octal PSRAM DMA!
  int target = (pclk_hz >= 14000000U) ? 12 : 10;
  if (v_res % target == 0) return target;
  const int candidates[] = {12, 10, 8, 6, 4, 2, 1};
  for (int i = 0; i < (int)(sizeof(candidates) / sizeof(candidates[0])); i++) {
    if (candidates[i] <= target && (v_res % candidates[i] == 0)) return candidates[i];
  }
  return 10;
}

bool boot_guard_verify_partition_image(const esp_partition_t* part) {
  if (!part) return false;
  esp_partition_pos_t pos = {
    .offset = part->address,
    .size   = part->size
  };
  esp_image_metadata_t meta = {0};
  return (esp_image_verify(ESP_IMAGE_VERIFY, &pos, &meta) == ESP_OK);
}

bool boot_guard_os_begin(void) {
  ensure_rtc_init();
  uint8_t nvs_fails = 0;
  nvs_handle_t h;
  if (nvs_open("bootcfg", NVS_READWRITE, &h) == ESP_OK) {
    nvs_get_u8(h, "boot_fails", &nvs_fails);
    uint8_t next = (nvs_fails < 250) ? (uint8_t)(nvs_fails + 1) : 250;
    nvs_set_u8(h, "boot_fails", next);
    nvs_commit(h);
    nvs_close(h);
  }
  s_rtcState.boot_fails++;
  return (nvs_fails >= 2 || s_rtcState.boot_fails >= 3);
}

void boot_guard_arm_wdt(uint32_t timeout_ms) {
  if (timeout_ms < 4000) timeout_ms = 4000;
  esp_task_wdt_config_t cfg = {
    .timeout_ms = timeout_ms,
    .idle_core_mask = 0,
    .trigger_panic = true
  };
  esp_task_wdt_reconfigure(&cfg);
  esp_task_wdt_add(NULL);
}

void boot_guard_feed_wdt(void) {
  esp_task_wdt_reset();
}

void boot_guard_os_confirm_healthy(void) {
  ensure_rtc_init();
  s_rtcState.boot_fails = 0;
  esp_ota_mark_app_valid_cancel_rollback();

  nvs_handle_t h;
  if (nvs_open("bootcfg", NVS_READWRITE, &h) == ESP_OK) {
    nvs_set_u8(h, "boot_fails", 0);
    nvs_set_u8(h, "boot_ok", 1);
    nvs_set_u8(h, "trial_left", 0);
    nvs_commit(h);
    nvs_close(h);
  }
}

void boot_guard_set_display_trial(uint8_t trial_mhz) {
  if (trial_mhz != 12 && trial_mhz != 14 && trial_mhz != 16 && trial_mhz != 18) return;
  nvs_handle_t h;
  if (nvs_open("bootcfg", NVS_READWRITE, &h) == ESP_OK) {
    nvs_set_u8(h, "trial_mhz", trial_mhz);
    nvs_commit(h);
    nvs_close(h);
  }
}

uint8_t boot_guard_consume_display_trial(void) {
  uint8_t mhz = 0;
  nvs_handle_t h;
  if (nvs_open("bootcfg", NVS_READWRITE, &h) == ESP_OK) {
    if (nvs_get_u8(h, "trial_mhz", &mhz) == ESP_OK && mhz != 0) {
      // Clear IMMEDIATELY before display init so any crash/black-screen auto-reverts!
      nvs_set_u8(h, "trial_mhz", 0);
      nvs_commit(h);
    } else {
      mhz = 0;
    }
    nvs_close(h);
  }
  if (mhz != 12 && mhz != 14 && mhz != 16 && mhz != 18) return 0;
  return mhz;
}

uint8_t boot_guard_recovery_resolve_slot(const esp_partition_t* ota0,
                                         const esp_partition_t* ota1,
                                         bool* out_did_rollback) {
  if (out_did_rollback) *out_did_rollback = false;
  ensure_rtc_init();

  uint8_t slot = 0, prev_slot = 0, boot_ok = 1, trial_left = 0, boot_fails = 0;
  nvs_handle_t h;
  if (nvs_open("bootcfg", NVS_READWRITE, &h) == ESP_OK) {
    nvs_get_u8(h, "ota_slot", &slot);
    nvs_get_u8(h, "prev_slot", &prev_slot);
    nvs_get_u8(h, "boot_ok", &boot_ok);
    nvs_get_u8(h, "trial_left", &trial_left);
    nvs_get_u8(h, "boot_fails", &boot_fails);
    if (slot > 1) slot = 0;
    if (prev_slot > 1) prev_slot = 0;

    bool ota0_ok = boot_guard_verify_partition_image(ota0);
    bool ota1_ok = boot_guard_verify_partition_image(ota1);

    // Trigger automatic A/B rollback if new slot crashed >= 3 times or exhausted trial boots!
    bool need_rollback = false;
    if ((slot == 0 && !ota0_ok && ota1_ok) || (slot == 1 && !ota1_ok && ota0_ok)) {
      need_rollback = true;
    } else if (boot_fails >= 3) {
      need_rollback = true;
    } else if (boot_ok == 0) {
      if (trial_left > 0) {
        nvs_set_u8(h, "trial_left", (uint8_t)(trial_left - 1));
      } else {
        need_rollback = true;
      }
    }

    if (need_rollback) {
      uint8_t alt = (prev_slot != slot) ? prev_slot : (uint8_t)(slot ^ 1);
      bool alt_ok = (alt == 1) ? ota1_ok : ota0_ok;
      if (alt_ok) {
        slot = alt;
        nvs_set_u8(h, "ota_slot", slot);
        nvs_set_u8(h, "boot_ok", 1);
        nvs_set_u8(h, "boot_fails", 0);
        nvs_set_u8(h, "trial_left", 0);
        s_rtcState.boot_fails = 0;
        if (out_did_rollback) *out_did_rollback = true;
      }
    }

    nvs_commit(h);
    nvs_close(h);
  }
  return (slot == 1) ? 1 : 0;
}
