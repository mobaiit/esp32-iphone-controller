// Onboard-screen UI adapter: implements src/boardui/ui_ble_adapter.h on the BLE core.
// Pairing opens on demand from the screen (no reboot, bonds kept); switching bonded
// phones never opens pairing; clear_slot removes one bond, clear_all removes all.
#ifdef LCKFB_SZPI
#include "src/boardui/ui_ble_adapter.h"
#include "ble_link.h"
#include "ble_hid.h"
#include "hid_mode.h"
#include "netcfg.h"
#include "logbuf.h"
#include "cli_link.h"

namespace ui_ble {

bool open_pairing(uint32_t window_ms, int kind) {
  ble_pair_open_window(window_ms, true, kind);
  return true;
}
int pairing_kind() { return ble_pair_kind(); }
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

void clear_computers() { cli_forget_all(); }

void open_provisioning() { net_request("{\"mode\":\"apopen\"}"); }
void close_provisioning() { net_request("{\"mode\":\"apclose\"}"); }
void log_line(const char *line) { board_log("ui: %s", line); }
}  // namespace ui_ble
#endif
