# Build instructions

## Toolchain (installed 2026-12-26)

- `~/workspace/tools/bin/arduino-cli` 1.6.1, config `~/workspace/tools/arduino-cli.yaml`
- esp32 core **3.3.13** (chosen for upstream compatibility; 4.0.0 exists)
- NimBLE-Arduino **2.5.0** in `~/workspace/tools/arduino-user/libraries/NimBLE_Arduino-2.5.0`
  (zip pre-downloaded with curl from downloads.arduino.cc, unzipped by hand)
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

## Full firmware (Lichuang SZPI ESP32-S3, verified 2026-12-26)

Upstream `onehumanbeing/esp32-iphone-agent` `hardware/hid_bridge` is forked into
`firmware/hid_bridge/` (LICENSE/NOTICE at repo root; MIT core, `src/airplay/`
GPL-3.0, `LICENSE-ZECTRIX` kept). Our additions: `src/boardui/` (screen UI),
`ui_adapter.cpp`, slot model + on-demand pairing in `ble_link.cpp`,
`ble_hid_release_all()` in `ble_hid.cpp`, `LCKFB_SZPI` target in
`board_support.cpp` / `hid_bridge.ino`.

```bash
cd ~/workspace/esp32-iphone-controller/firmware
DEFS="-DHID_TRANSPORT_BLE=1 -DLCKFB_SZPI=1 -include $PWD/hid_bridge/nimble_cfg.h"
~/workspace/tools/bin/arduino-cli --config-file ~/workspace/tools/arduino-cli.yaml compile \
  -b 'esp32:esp32:esp32s3:USBMode=default,CDCOnBoot=cdc,FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB' \
  --build-property "compiler.cpp.extra_flags=$DEFS" \
  --build-property "compiler.c.extra_flags=$DEFS" \
  --build-property "compiler.c.elf.extra_flags=-Wl,--wrap=tinyusb_init" \
  --output-dir /tmp/hid_bridge_build hid_bridge
```

Result 2026-12-26: **builds clean, 1,571,965 bytes (49% of 3 MB app partition),
119,028 bytes globals.** Merged image: `/tmp/hid_bridge_build/hid_bridge.ino.merged.bin`
(16 MB, flash at 0x0). Not flashed yet.

Pairing/switching behaviour in this build:

- Pairing window is **shut at boot**; tap 配对新手机 (or long-press BOOT 1.5 s)
  to open a 180 s window any time, no reboot. 取消 closes it; one new bond
  closes it automatically. The newly paired phone takes a user slot and
  becomes the HID target; the previous phone's input is released and its
  link dropped.
- 4 user slots persisted in NVS (`uislots`), synced from known phones.
  Switching releases HID input, drops other phone peers, and only the chosen
  bonded phone is trusted (`ble_hid_trusted` desired-phone gate) — no
  re-pairing, no reboot, no pairing window.
- 单槽清除 deletes only that bond (`deleteBond`) + slot/phone/known records;
  清除全部 reuses upstream `ble_unpair()` and then closes the pairing window.
- Status screen fed every 500 ms from `loop()`: HID / CLI (BLE/WiFi/USB) /
  Wi-Fi IP / AirPlay state / slots. CLI status JSON gains `"pair"` (seconds
  left) and `"slot"` (current slot) plus `"board":"lckfb-szpi","ui":1`.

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
- Everything BLE on real phones: screen pairing landing in a slot, iOS
  auto-reconnect after switch/disconnect, old phone nearby trying to reclaim
  HID, AssistiveTouch device naming, AirPlay + CLI regression.

## Phone slots: no fixed count, 180-day expiry (2026-12-26)

- UI slot list is dynamic; the real ceiling is the NimBLE bond store,
  raised 8 -> 24 bonds / 48 -> 120 CCCDs in `nimble_cfg.h` (fits the 20 KB
  NVS partition; shared with Mac/CLI bonds). Slot page scrolls 4 rows/page
  with `<` `>` buttons and a page indicator.
- Each slot records last encrypted connect (`uislots` s2/names2, migrated
  from the old 4-slot s/names). Idle over 180 days -> bond + slot deleted
  (checked at boot and hourly via `ble_ui_slots` cadence).
- Time source: SNTP (`ntp.aliyun.com`, `pool.ntp.org`) once Wi-Fi STA gets
  an IP; fallback estimates from last known epoch + cumulative powered-on
  time persisted hourly. A board that never had either stamps slots when
  the clock first lands, so nothing expires before then.
- Flashed app partition only, Hash verified. Not yet verified on hardware:
  >4 phones listed/scrolled, SNTP landing, expiry (needs a faked old stamp).

## Architecture/UI split build (2026-12-26, flashed)

Status/control panels split (ui:2), pairing outcome state machine
(`pairo`/`pairk` in status JSON), flow result pages, UI task on the
8 s task watchdog. Design + Espressif对照: `docs/system-architecture.md`.
Build: 1,659,838 bytes (52% of 3 MB app), globals 128,584 bytes.
Flashed app partition only via COM8 460800, Hash verified; BLE CLI
identity advertising after boot (helper scan -37 dBm). Note: /tmp may
be full on the build VM; use a workspace output dir + TMPDIR there.

## CLI link robustness + pairing UX (2026-12-26 late, flashed)

Intermittent CLI ping failures traced to `cli_send_ctrl`: status (1 Hz)
and replies share the 'B' frame counter, and a notify that timed out
waiting for NimBLE host buffers dropped the whole CLI session. The
helper rejects counter gaps, so the fix keeps the wire protocol: on BLE
a failed notify means the frame was never queued, so only that frame is
dropped and the counter advances only for frames that went out (no gap,
no nonce reuse of a transmitted frame). TCP/USB partial sends still drop
(byte-stream desync). Incoming counter gaps resync forward; replays are
ignored. Command queue full now answers `<id> err busy` instead of a
silent drop. TX task drains all replies before status; status notify
timeout 500 -> 150 ms. Screen: brightness needs a ~0.6 s still long-press
before sliding; pairing cancel returns straight to the control panel,
timeout/success results return there too; tapping 配对手机/配对电脑 with
an existing pairing shows a detail page (current device, one state
未连接/等待配对/已连接) and asks before re-pairing; that single state
wording is used on status, control, pairing and detail pages. Current
computer tracked in cli_link (`last` NVS key, label `PC-XXXX`).
Build: 1,662,674 bytes (52% of 3 MB app), globals 128,768 bytes.
Flashed app partition only via COM8 460800, Hash verified, NVS kept.
Also: BLE supervision timeout 4 s -> 10 s, advertise() never blocks the
TX task on advLock (50 ms cap, retried next loop), disconnect reason and
granted conn params go to the board log, and a newly authenticated paired
computer takes the CLI session over instead of being dropped when another
paired client (e.g. an esp32agent daemon) still holds it.
