#pragma once
// Integration layer contract between the onboard UI and the BLE core.
// Implemented on top of the upstream fork (ble_pair_open/close/left_ms,
// bond store, phones[]/NVS). Headline rules:
//  - pairing opens on demand from the screen, any time, no reboot;
//  - switching bonded phones never opens pairing and never reboots;
//  - clear_slot removes only that phone's bond; clear_all is the nuclear one.
#include <cstdint>

namespace ui_ble {

// Open a fresh pairing window (bonds kept). window_ms is a safety countdown.
// kind: 1 = phone (app identity, HID), 2 = computer (CLI identity, commands).
bool open_pairing(uint32_t window_ms, int kind = 1);
int pairing_kind();             // kind of the open window, 0 when closed
void close_pairing();
uint32_t pairing_left_ms();     // 0 when closed
bool pairing_open();

// Make `slot` the HID target: release input, drop current HID peer,
// accept only that bonded phone as target. No pairing window.
bool switch_to_slot(int slot);
void disconnect_current();      // keep the bond
bool clear_slot(int slot);      // delete only this slot's bond + metadata
void clear_all_bonds();
void clear_computers();         // delete paired-computer (CLI) records only; phones kept

// Provisioning: open passwordless hotspot + config page (180 s cap in netcfg).
void open_provisioning();
void close_provisioning();

// UI flow events go through the core log (tag "ui:"), never Serial directly.
void log_line(const char *line);

}  // namespace ui_ble
