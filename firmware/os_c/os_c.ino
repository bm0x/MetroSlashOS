#include <Arduino.h>
#include <boot_guard.h>
#include "src/ms_shell.h"

// Minimal 10-line C bootstrap: immediately hands 100% control to Pure-C FreeRTOS
// MetroSlashOS v3.0 Engine (ZERO LVGL, ZERO Arduino UI/Wi-Fi/WebServer overhead!).
void setup() {
  Serial.begin(115200);
  delay(80);
  metro_os_main();
  vTaskDelete(NULL); // Free default Arduino loopTask SRAM immediately!
}

void loop() {
  vTaskDelay(portMAX_DELAY);
}
