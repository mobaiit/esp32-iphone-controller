# Build instructions

## Toolchain (installed 2026-12-26)

- `~/workspace/tools/bin/arduino-cli` 1.6.1, config `~/workspace/tools/arduino-cli.yaml`
- esp32 core **3.3.13** (chosen for upstream compatibility; 4.0.0 exists)
- Note: arduino-cli's own downloader fails through this network's proxy
  (TLS handshake / proxy auth). Packages were pre-downloaded with curl into
  `~/workspace/tools/arduino-data/staging/packages/` and installed from cache.
  Repeat that trick for any new core/library downloads.

## UI module smoke build (verified)

```bash
cd ~/workspace/tools
./bin/arduino-cli --config-file arduino-cli.yaml compile \
  --fqbn 'esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,USBMode=hwcdc,CDCOnBoot=cdc,PartitionScheme=app3M_fat9M_16MB' \
  --output-dir /tmp/ui_test_build \
  ~/workspace/esp32-iphone-controller/firmware/test/ui_test
```

Result 2026-12-26: **builds clean, 337,566 bytes (10% of 3 MB app partition),
25,356 bytes globals.** This is the UI module + stub BLE adapter only —
not the full firmware.

## Full firmware (pending upstream integration)

Fork `onehumanbeing/esp32-iphone-agent` `hardware/hid_bridge`, keep
LICENSE/NOTICE (MIT core; `src/airplay/` GPL-3.0), then:

1. Add `src/ui/board_ui.cpp` + fonts to the sketch, call `board_ui::begin()`
   in setup, feed `board_ui::set_status()` from `statusJson()`'s sources.
2. Implement `ui_ble_adapter.h`:
   - `open_pairing` -> `ble_pair_open()` (already on-demand, bonds kept);
     remove/relax the power-up-only restriction so screen pairing is the
     primary path (keep window-closed rejection of unknown bonds).
   - slot model over `phones[8]`/NVS `blephone`: 4 user slots, name,
     current target; `switch_to_slot` releases HID input, drops current
     HID peer, accepts only the chosen bonded phone.
   - `clear_slot` deletes one bond (NimBLE deleteBond) + slot metadata;
     `clear_all_bonds` -> existing `ble_unpair()`.
3. Build with upstream's flash.sh settings (NimBLE-Arduino, nimble_cfg.h
   force-include, HID transport BLE, 16 MB flash, OPI PSRAM).

## Flashing (needs user go-ahead; not done yet)

Board on user's PC: COM8 = CH340K UART (flash/log), COM7 = native USB CDC.
Via the helper on the PC, e.g. esptool:

```text
py -3.12 -m esptool --chip esp32s3 --port COM8 write-flash 0x0 <merged.bin>
```

Back up current firmware first:
`py -3.12 -m esptool --chip esp32s3 --port COM8 read-flash 0 0x1000000 backup.bin`

## Untested on hardware

- Touch axis mapping (assumed ui_x=raw_y, ui_y=239-raw_x), MADCTL 0x60
  orientation, panel offsets, backlight polarity, SPI mode 2 at 40 MHz.
- Everything BLE (pairing/switching) until the adapter is implemented.
