#pragma once
// Integration layer contract between the onboard UI and the BLE core.
// Simplified 2026-12-28: the screen only shows state and opens the
// upstream pairing window (one entry, phone or computer); pairing,
// bonds and peer management are the upstream core's business again.
#include <cstdint>

namespace ui_ble {

void open_pairing();            // upstream ble_pair_open(): 3-minute window, bonds kept
void close_pairing();
uint32_t pairing_left_ms();     // 0 when closed
bool pairing_open();
void clear_all_bonds();         // upstream ble_unpair(): all bonds + paired computers

// Provisioning: open passwordless hotspot + config page (180 s cap in netcfg).
void open_provisioning();
void close_provisioning();

// UI flow events go through the core log (tag "ui:"), never Serial directly.
void log_line(const char *line);

}  // namespace ui_ble
