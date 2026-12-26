# Hardware notes

Target: user's existing ESP32-S3 board with an attached screen.

Known:

- ESP32-S3 QFN56 revision v0.2, dual-core 240 MHz, Wi-Fi + BT 5 LE
- Embedded PSRAM 8 MB (AP_3v3)
- Flash 16 MB quad 3.3 V (N16R8 class), 40 MHz crystal
- Native USB TinyUSB CDC composite; CH340K UART also present
- Current firmware esp32agent v0.2.18, HID mode BLE

Unknown and required before display bring-up:

- Screen size, resolution, driver IC, interface
- Display pins and backlight control
- Touch presence, touch IC, bus and pins
- Button GPIOs
- Battery/charging/electric-level detection

Do not record MAC addresses, device IDs, Bluetooth addresses, Wi-Fi passwords, or keys in this repository.
