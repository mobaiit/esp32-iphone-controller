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
bool open_pairing(uint32_t window_ms);
void close_pairing();
uint32_t pairing_left_ms();     // 0 when closed
bool pairing_open();

// Make `slot` the HID target: release input, drop current HID peer,
// accept only that bonded phone as target. No pairing window.
bool switch_to_slot(int slot);
void disconnect_current();      // keep the bond
bool clear_slot(int slot);      // delete only this slot's bond + metadata
void clear_all_bonds();

}  // namespace ui_ble
