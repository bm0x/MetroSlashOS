#pragma once
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Forces the ESP32-S3 into Hardware Mask ROM USB/UART Download Mode
 * using a true full-chip digital system reset (esp_rom_software_reset_system),
 * instead of esp_restart() which only triggers CPU-core resets in ESP-IDF 6.x.
 */
void esp32s3_force_rom_download_boot(void) __attribute__((noreturn));

#ifdef __cplusplus
}
#endif
