#pragma once
// Board: Lichuang (LCSC) SZPI ESP32-S3 development board ("实战派"),
// model LCKFB-SZPI-ESP32-S3-VA. Sources: wiki.lckfb.com SZPI ESP32-S3 docs
// (introduction + LCD chapters) and community board profiles cross-checked
// 2026-12-26. Verify on hardware before relying on touch orientation.
//
// Module: ESP32-S3-WROOM-1-N16R8 (16 MB flash, 8 MB octal PSRAM)
// USB: CH334F hub -> CH340K UART (COM8 on the user's PC) + native USB-OTG
//      TinyUSB CDC composite (COM7). IO35/36/37 are used by octal PSRAM.

#define BOARD_NAME                  "LCKFB SZPI ESP32-S3"

// Display: 2.0" IPS, ST7789, SPI, 240x320 native (use 320x240 landscape)
#define BOARD_DISPLAY_DRIVER        ST7789
#define BOARD_DISPLAY_WIDTH         320
#define BOARD_DISPLAY_HEIGHT        240
#define BOARD_DISPLAY_NATIVE_WIDTH  240
#define BOARD_DISPLAY_NATIVE_HEIGHT 320
#define BOARD_LCD_SPI_HOST          2 /* SPI3_HOST in ESP-IDF numbering varies; confirm in framework */
#define BOARD_PIN_LCD_MOSI          40
#define BOARD_PIN_LCD_SCK           41
#define BOARD_PIN_LCD_DC            39
#define BOARD_PIN_LCD_BL            42 /* active-low, inverted PWM (5 kHz) */
#define BOARD_PIN_LCD_RST           (-1) /* tied to system reset */
// LCD CS is NOT a GPIO: it is bit 0 of the PCA9557 I2C IO expander.
// Init order: I2C -> PCA9557 -> LCD. Prime SPI mode 2 while CS stays high.
#define BOARD_LCD_CS_VIA_PCA9557    1
#define BOARD_PCA9557_I2C_ADDR      0x19
#define BOARD_PCA9557_BIT_LCD_CS    0
#define BOARD_PCA9557_BIT_PA_EN     1
#define BOARD_PCA9557_BIT_DVP_PWDN  2

// Touch: FT6336 capacitive, I2C, polling (no dedicated INT/RST GPIO)
#define BOARD_TOUCH_DRIVER          FT6336
#define BOARD_TOUCH_I2C_ADDR        0x38
#define BOARD_PIN_I2C_SDA           1
#define BOARD_PIN_I2C_SCL           2
#define BOARD_I2C_FREQ_HZ           100000

// Buttons: BOOT button is a user button (auto-download circuit handles flashing)
#define BOARD_PIN_BUTTON_USER       0

// Other onboard peripherals (not required for this project):
// GC0308 camera, ES8311 DAC (I2C 0x18), ES7210 ADC (I2C 0x41),
// QMI8658 IMU, TF card (1-bit SD), NS4150B speaker amp (PA_EN via PCA9557).
