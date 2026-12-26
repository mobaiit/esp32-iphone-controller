#pragma once
// Onboard status / pairing UI for the Lichuang SZPI ESP32-S3 board.
// Own implementation: minimal ST7789 SPI driver + FT6336 touch polling.
// The UI never touches NimBLE directly; it calls the adapter functions
// declared in ui_ble_adapter.h, implemented by the firmware integration layer.
#include <Arduino.h>
#include <cstdint>

namespace board_ui {

struct SlotInfo {
  bool bonded = false;
  bool connected = false;
  bool current = false;
  char name[24] = {0};
};

struct Status {
  bool hid_connected = false;
  bool cli_connected = false;
  char cli_via[8] = {0};        // "BLE" / "WiFi" / "USB" / ""
  bool wifi_connected = false;
  char ip[16] = {0};
  int airplay = 0;              // 0 idle, 1 connected, 2 streaming
  char ble_name[32] = {0};
  char fw_version[16] = {0};
  SlotInfo slots[4];
};

bool begin();                   // I2C -> PCA9557 -> LCD -> touch; starts UI task
void set_status(const Status &s);  // thread-safe snapshot update from core code
void open_pairing_page();       // e.g. BOOT long-press from core code

}  // namespace board_ui
