#include "esp32s3_rom_boot.h"
#include "soc/soc.h"
#include "soc/rtc_cntl_reg.h"
#include "soc/usb_serial_jtag_reg.h"
#include "esp_rom_sys.h"
#include "esp_rom_uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

void esp32s3_force_rom_download_boot(void) {
  // 1. Flush UART0 TX so any final serial logs finish cleanly
  esp_rom_output_tx_wait_idle(0);

  // 2. Disable ROM print callbacks that could stall shutdown
  esp_rom_install_channel_putc(1, NULL);
  esp_rom_install_channel_putc(2, NULL);

  // 3. Ensure internal USB-Serial/JTAG PHY is selected & pad enabled
  //    so BOTH UART0 (CH343) and native USB D+/D- respond in ROM Download Mode
  CLEAR_PERI_REG_MASK(RTC_CNTL_USB_CONF_REG,
                      (RTC_CNTL_SW_HW_USB_PHY_SEL | RTC_CNTL_SW_USB_PHY_SEL));
  CLEAR_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_PHY_SEL);
  SET_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_USB_PAD_ENABLE);

  // 4. Latch hardware RTC force-download bit BEFORE full digital system reset
  portDISABLE_INTERRUPTS();
  REG_SET_BIT(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);

  // 5. Execute true full-chip digital system reset (RTC_CNTL_SW_SYS_RST)
  //    so the Mask ROM re-evaluates RTC_CNTL_OPTION1_REG and enters download mode!
  esp_rom_software_reset_system();

  while (1) {
    // Unreachable
  }
}
