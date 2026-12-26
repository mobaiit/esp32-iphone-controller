#pragma once
// Display abstraction: UI code must not depend on a specific panel driver or pin map.
#include "device_status.h"

struct DisplayHal {
  virtual ~DisplayHal() = default;
  virtual bool begin() = 0;
  virtual int width() const = 0;
  virtual int height() const = 0;
  virtual void set_brightness(uint8_t percent) = 0;
  virtual void render_status(const DeviceStatus& status) = 0;
  virtual void render_pairing(const DeviceStatus& status) = 0;
  virtual void render_slots(const DeviceStatus& status) = 0;
};
