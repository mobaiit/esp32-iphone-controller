// Onboard-screen UI adapter: implements src/boardui/ui_ble_adapter.h on
// the upstream BLE core. The screen opens the upstream pairing window;
// everything else (bonds, peers, identities) is upstream logic.
#ifdef LCKFB_SZPI
#include "src/boardui/ui_ble_adapter.h"
#include "ble_link.h"
#include "ble_hid.h"
#include "hid_mode.h"
#include "netcfg.h"
#include "logbuf.h"

namespace ui_ble {

void open_pairing() { ble_pair_open(); }
void close_pairing() { ble_pair_close(); }
uint32_t pairing_left_ms() { return ble_pair_left_ms(); }
bool pairing_open() { return ble_pair_window_open(); }
void clear_all_bonds() {
  if (hid_ble()) ble_hid_release_all();
  ble_unpair();  // upstream: forgets everything, opens a fresh pairing window
}
void open_provisioning() { net_request("{\"mode\":\"apopen\"}"); }
void close_provisioning() { net_request("{\"mode\":\"apclose\"}"); }
void log_line(const char *line) { board_log("ui: %s", line); }
}  // namespace ui_ble
#endif
