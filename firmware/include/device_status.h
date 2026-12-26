#pragma once
// Placeholder interface only. No upstream code copied.
#include <cstdint>

enum class HidState { Disconnected, Connected, Switching, Pairing, Error };
enum class CliState { Disconnected, Ble, Wifi, Usb };
enum class AirPlayState { Idle, Connected, Streaming };

struct DeviceStatus {
  HidState hid = HidState::Disconnected;
  CliState cli = CliState::Disconnected;
  AirPlayState airplay = AirPlayState::Idle;
  int current_slot = -1;       // -1 = none
  int target_slot = -1;        // -1 = none
  uint32_t pairing_left_ms = 0;
  bool wifi_connected = false;
  uint8_t battery_percent = 0; // 0 = unknown / no battery monitor
  bool charging = false;
};
