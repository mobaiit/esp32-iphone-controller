// Standalone compile/smoke test for the onboard UI module (stub BLE adapter).
// Build: arduino-cli compile --fqbn esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,USBMode=hwcdc,CDCOnBoot=cdc firmware/test/ui_test
#include "../../hid_bridge/src/boardui/board_ui.h"
#include "../../hid_bridge/src/boardui/ui_ble_adapter.h"
#include "../../hid_bridge/src/boardui/board_ui.cpp"
#include <cstring>

// --- stub adapter: pairing window timer only, no real BLE ---
static uint32_t pair_deadline = 0;
bool ui_ble::open_pairing(uint32_t window_ms) { pair_deadline = millis() + window_ms; return true; }
void ui_ble::close_pairing() { pair_deadline = 0; }
uint32_t ui_ble::pairing_left_ms() {
  int32_t left = (int32_t)(pair_deadline - millis());
  return left > 0 ? (uint32_t)left : 0;
}
bool ui_ble::pairing_open() { return pairing_left_ms() > 0; }
bool ui_ble::switch_to_slot(int) { return true; }
void ui_ble::disconnect_current() {}
bool ui_ble::clear_slot(int) { return true; }
void ui_ble::clear_all_bonds() {}

void setup() {
  Serial.begin(115200);
  board_ui::begin();
  board_ui::Status st;
  strncpy(st.ble_name, "ESP32 Agent", sizeof(st.ble_name) - 1);
  strncpy(st.fw_version, "0.3.0-ui-test", sizeof(st.fw_version) - 1);
  st.slots[0].bonded = true; st.slots[0].connected = true; st.slots[0].current = true;
  strncpy(st.slots[0].name, "iPhone", sizeof(st.slots[0].name) - 1);
  st.hid_connected = true;
  board_ui::set_status(st);
}

void loop() { delay(1000); }
