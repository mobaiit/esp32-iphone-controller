# Firmware source placeholder

This directory intentionally contains no copied upstream code yet.

Planned modules:

- `ui/` — status, pairing, slot and settings screens; emits user events only.
- `ble_manager/` — on-demand pairing, bonded-slot switching, disconnect, clear bonds.
- `status/` — single `DeviceStatus` model shared by screen, CLI status and logs.

Before implementation:

1. Confirm screen driver/pins/touch/buttons and fill in the board config header.
2. Decide fork baseline, repository name, public/private, and AirPlay/CLI compatibility.
3. Preserve upstream LICENSE/NOTICE and GPL-3.0 obligations if AirPlay code is retained.
