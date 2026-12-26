#pragma once
// Board configuration placeholder for the user's existing ESP32-S3 display board.
//
// Verified SoC/module facts:
// - ESP32-S3 QFN56 revision v0.2, dual-core 240 MHz, Wi-Fi + BT 5 LE
// - Embedded PSRAM 8 MB (AP_3v3), Flash 16 MB quad 3.3 V (N16R8 class)
// - Native USB TinyUSB CDC composite; CH340K UART also present
//
// TODO: fill in after confirming the actual screen and board wiring.
// Do not guess pins. Do not add MAC addresses, device IDs, or secrets here.

// #define BOARD_DISPLAY_DRIVER      /* e.g. ST7789 / ILI9341 / GC9A01 / CO5300 */
// #define BOARD_DISPLAY_WIDTH       /* pixels */
// #define BOARD_DISPLAY_HEIGHT      /* pixels */
// #define BOARD_DISPLAY_INTERFACE   /* SPI / QSPI / parallel / RGB */
// #define BOARD_PIN_LCD_CS          /* GPIO */
// #define BOARD_PIN_LCD_DC          /* GPIO */
// #define BOARD_PIN_LCD_RST         /* GPIO or -1 */
// #define BOARD_PIN_LCD_SCK         /* GPIO */
// #define BOARD_PIN_LCD_MOSI        /* GPIO */
// #define BOARD_PIN_LCD_MISO        /* GPIO or -1 */
// #define BOARD_PIN_LCD_BL          /* GPIO or -1 */
// #define BOARD_TOUCH_DRIVER        /* none / CST816 / FT6336 / ... */
// #define BOARD_PIN_TOUCH_SDA       /* GPIO */
// #define BOARD_PIN_TOUCH_SCL       /* GPIO */
// #define BOARD_PIN_TOUCH_INT       /* GPIO or -1 */
// #define BOARD_PIN_TOUCH_RST       /* GPIO or -1 */
// #define BOARD_PIN_BUTTON_PAIR     /* GPIO or -1 if touch-only */
// #define BOARD_PIN_BATTERY_ADC     /* GPIO or -1 */
