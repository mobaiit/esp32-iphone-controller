// BLE GATT link to the iOS app (docs/ble-protocol.md): cmd/reply, status heartbeat,
// video chunks and the encrypted `net` characteristic. h2zero NimBLE-Arduino; build with flash.sh
// (it force-includes nimble_cfg.h, the host buffer sizes).
#pragma once
#include <Arduino.h>

void ble_begin(const String &name);
bool ble_connected();
bool ble_app_connected();  // an encrypted (bonded) link: the app, not the CLI
bool ble_app_active();     // that link, and the app sent a real command lately: it holds the board
// Where a command came from, and where its reply goes.
const char FROM_APP = 'a', FROM_CLI = 'c';

void ble_push_cmd(char origin, const char *line, size_t n);
bool ble_pop_cmd(String &line, char &origin, uint32_t wait_ms, uint32_t *recv = nullptr);  // next command, oldest first
void ble_reply_timing(uint32_t recv, uint32_t queued, uint32_t ran);  // for the next ble_reply: logged when slow
void ble_reply(const String &line, char dest = FROM_APP);         // queued; sent before any further video
void ble_status(const String &json);               // latest wins; sent before any further video
void ble_cli_status(String full, String compact);  // to the CLI, the form that fits its MTU
size_t ble_video_room();                           // payload bytes per video notify; 0 = nobody listening
bool ble_app_video_yields();                       // the app idle and a computer linked: no app video over BLE (ble_slots.h)
bool ble_video_send(const uint8_t *p, size_t n);   // waits for free buffers; false = gave up
void ble_unpair();

uint16_t ble_mtu();
uint8_t ble_phy();       // 1 or 2 (Mbit)
uint32_t ble_kbps();     // video bytes out, last second
uint32_t ble_drops();    // video notifies we failed to send
uint32_t ble_reply_drops();  // replies that never got out to a subscribed peer
unsigned ble_tx_stack_left();  // the ble_tx task's smallest free stack so far, in bytes
int ble_peers();         // connected centrals
// For the `diag` lines: running totals since boot; maxWaitMs (the longest a notify waited for the host to take it,
// any channel) restarts on every call.
struct BleDiag {
  uint32_t videoNotifies, videoBytes, waits, maxWaitMs;
};
BleDiag ble_diag();
// The app's link now: interval (1.25 ms units), peripheral latency, supervision timeout (10 ms). False: none.
// On a BLE HID board the same link carries the mouse and keyboard.
bool ble_app_conn(uint16_t *interval, uint16_t *latency, uint16_t *timeout);

// For cli_link.cpp (slot = the peer's connection slot).
bool ble_pair_window_open();
void ble_pair_open();          // a new pairing window, bonds kept (the StopWatch's blue on its status page)
// On-demand pairing window of a chosen length (the onboard screen's "pair" button).
// for_ui: a phone bonded in this window takes a user slot and becomes the HID target.
// kind: 0 = either (legacy callers: boot/StopWatch/esp32agent), 1 = phone only
// (app identity "ESP32 Agent XXXX", HID), 2 = computer only (CLI identity
// "CLI ESP32 Agent XXXX", command channel). Screen entries pass 1 or 2 so the
// two pairings never share a window or hide each other's identity.
void ble_pair_open_window(uint32_t window_ms, bool for_ui = false, int kind = 0);
int ble_pair_kind();           // kind of the open window, 0 when closed/legacy
void ble_pair_close();         // shut it now (yellow on the pairing page)
// Pairing-window outcome state machine (single source of truth for the
// screen UI and the status JSON): a window ends exactly one way, and the
// UI shows that result instead of guessing from "window closed".
enum BlePairOutcome {
  BLE_PAIR_NONE = 0,      // no window since boot
  BLE_PAIR_OPEN = 1,      // window open, waiting
  BLE_PAIR_PAIRED = 2,    // a new bond landed and closed the window
  BLE_PAIR_TIMEOUT = 3,   // countdown ran out with no new bond
  BLE_PAIR_CANCELLED = 4  // user/other flow shut it early
};
void ble_pair_close_with(BlePairOutcome outcome);
int ble_pair_outcome();       // BlePairOutcome of the latest window
int ble_pair_outcome_kind();  // kind (1 phone / 2 computer) of that window
uint32_t ble_pair_left_ms();   // what is left of it, 0 when closed

// User phone slots (onboard UI): every bonded phone, no fixed slot count (the NimBLE bond
// store, 24, is the ceiling); one desired HID target. Slots unused for 180 days expire.
// Switching never opens pairing and never reboots; only the desired phone is trusted.
struct BleUiSlot { bool bonded = false, connected = false, current = false; char name[24] = {0}; };
const int BLE_UI_MAX_SLOTS = 24;
int ble_ui_slots(BleUiSlot *out, int max);  // fills up to max, returns slot count
int ble_ui_current_slot();     // desired slot index, -1 when none chosen
bool ble_ui_switch(int slot);  // release HID input, drop other phone peers, target this slot
void ble_ui_disconnect_current();  // drop the current phone link, keep its bond
bool ble_ui_clear_slot(int slot);  // delete only this slot's bond + metadata
uint16_t ble_cli_mtu(int slot);
bool ble_cli_subscribed(int slot);
bool ble_cli_notify(int slot, const uint8_t *p, size_t n, bool video, uint32_t timeout_ms);
void ble_cli_request_mtu(int slot);  // ask the computer for a bigger MTU (handshake replies are 55 B)
void ble_cli_drop(int slot);
void ble_cli_push_cmd(const char *line, size_t n);

#ifdef HID_TRANSPORT_BLE
bool ble_hid_trusted(int handle);
bool ble_cmd_stale();  // the last popped command was queued before the phone's HID session changed
void ble_hid_subscribe(uint16_t handle, bool subscribed);
#endif
