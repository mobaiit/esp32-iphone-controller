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
  int cli_paired_count = 0;     // paired-computer records (detail page only)
  char cli_paired_label[16] = {0};  // current computer "PC-XXXX", "" if none
  bool wifi_connected = false;  // joined a home network (station mode)
  char wifi_mode[8] = {0};      // "ap" hotspot | "sta" | "none"
  char ip[16] = {0};
  char ap_ssid[32] = {0};       // provisioning hotspot name (no password)
  int airplay = 0;              // 0 idle, 1 connected, 2 streaming
  char ble_name[32] = {0};
  char fw_version[16] = {0};
  // Pairing-window state machine snapshot (core owns it, UI only renders):
  // outcome 0 none, 1 open, 2 paired, 3 timeout, 4 cancelled;
  // kind 1 phone, 2 computer. left_s ticks down while open.
  int pair_outcome = 0;
  int pair_kind = 0;
  int pair_left_s = 0;
  static constexpr int kMaxSlots = 24;  // = NimBLE bond store cap
  SlotInfo slots[kMaxSlots];
  int slot_count = 0;
};

bool begin();                   // I2C -> PCA9557 -> LCD -> touch; starts UI task
void set_status(const Status &s);  // thread-safe snapshot update from core code
void open_pairing_page();       // e.g. BOOT long-press from core code

}  // namespace board_ui
