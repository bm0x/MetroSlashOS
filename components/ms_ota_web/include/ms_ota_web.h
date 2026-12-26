#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool    active;
    bool    flashing;
    bool    done_ok;
    uint8_t progress_pct;
    char    url[36];
    char    status[36];
} ms_ota_web_state_t;

/**
 * @brief Starts lightweight Web OTA server on Core 0 (zero SRAM overhead until called).
 *        Uses active STA IP if connected, otherwise starts temporary SoftAP "MetroSlash-OTA".
 */
esp_err_t ms_ota_web_start(const char *sta_ip);

/**
 * @brief Stops Web OTA HTTP server cleanly.
 */
void ms_ota_web_stop(void);

/**
 * @brief Copies live Web OTA state snapshot for UI rendering.
 */
void ms_ota_web_get_state(ms_ota_web_state_t *out);

#ifdef __cplusplus
}
#endif
