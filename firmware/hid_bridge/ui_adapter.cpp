// Onboard-screen UI adapter: implements src/boardui/ui_ble_adapter.h on the BLE core.
// Pairing opens on demand from the screen (no reboot, bonds kept); switching bonded
// phones never opens pairing; clear_slot removes one bond, clear_all removes all.
#ifdef LCKFB_SZPI
#include "src/boardui/ui_ble_adapter.h"
#include "ble_link.h"
#include "ble_hid.h"
#include "hid_mode.h"

namespace ui_ble {

bool open_pairing(uint32_t window_ms) {
  ble_pair_open_window(window_ms, true);
  return true;
}
void close_pairing() { ble_pair_close(); }
uint32_t pairing_left_ms() { return ble_pair_left_ms(); }
bool pairing_open() { return ble_pair_window_open(); }

bool switch_to_slot(int slot) { return ble_ui_switch(slot); }
void disconnect_current() { ble_ui_disconnect_current(); }
bool clear_slot(int slot) { return ble_ui_clear_slot(slot); }
void clear_all_bonds() {
  if (hid_ble()) ble_hid_release_all();
  ble_unpair();
  ble_pair_close();  // screen flow: pairing starts only when the user taps "pair"
}

}  // namespace ui_ble
#endif
