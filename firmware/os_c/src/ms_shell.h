#pragma once
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Main entry point of MetroSlashOS v3.0 Pure-C Native Engine (Zero LVGL!).
 * Initializes hardware, pure-C Boot Guard, Core 0 Network/Storage Isolator,
 * and enters the VSYNC-locked Core 1 Visual & Touch Engine.
 */
void metro_os_main(void);

#ifdef __cplusplus
}
#endif
