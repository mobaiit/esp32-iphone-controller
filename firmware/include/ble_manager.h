#pragma once
// Placeholder interface only. Implementation will be written against the chosen fork baseline.
#include <cstdint>

struct BleManager {
  virtual ~BleManager() = default;

  // Headline requirement: open pairing on demand from the onboard screen.
  // No reboot, no replug. A timed window with countdown/cancel is expected.
  virtual bool open_pairing(int slot, uint32_t window_ms) = 0;
  virtual void cancel_pairing() = 0;
  virtual uint32_t pairing_left_ms() const = 0;

  // Switching between already-bonded phones must not pair or reboot.
  virtual bool switch_to_slot(int slot) = 0;
  virtual void disconnect_current() = 0;
  virtual bool clear_slot(int slot) = 0;
  virtual void clear_all_bonds() = 0;
};
