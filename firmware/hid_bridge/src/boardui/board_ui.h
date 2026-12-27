#pragma once
// Onboard status UI for the Lichuang SZPI ESP32-S3 board.
// Own implementation: minimal ST7789 SPI driver + FT6336 touch polling.
// Simplified 2026-12-28: the screen shows state, opens the upstream
// pairing window and provisioning, and sleeps; it manages nothing.
#include <Arduino.h>
#include <cstdint>

namespace board_ui {

struct Status {
  bool hid_connected = false;
  bool cli_connected = false;
  char cli_via[8] = {0};        // "BLE" / "WiFi" / "USB" / ""
  bool wifi_connected = false;  // joined a home network (station mode)
  char wifi_mode[8] = {0};      // "ap" hotspot | "sta" | "none"
  char ip[16] = {0};
  char ap_ssid[32] = {0};       // provisioning hotspot name (no password)
  int airplay = 0;              // 0 idle, 1 connected, 2 streaming
  char ble_name[32] = {0};
  char fw_version[16] = {0};
  int pair_left_s = 0;          // upstream pairing window seconds left, 0 closed
};

bool begin();                   // I2C -> PCA9557 -> LCD -> touch; starts UI task
void set_status(const Status &s);  // thread-safe snapshot update from core code
void open_pairing_page();       // e.g. BOOT long-press from core code

}  // namespace board_ui
