# Firmware layout

- `hid_bridge/` — the full firmware sketch: upstream fork (MIT; `src/airplay/`
  GPL-3.0) + our screen UI in `src/boardui/`, `ui_adapter.cpp`, and the
  slot/pairing changes in `ble_link.cpp`. Build: see `../BUILD.md`.
- `boards/lckfb_szpi_esp32s3/board_config.h` — target board pins.
- `test/ui_test/` — standalone UI compile/smoke test with a stub adapter.
- `include/` — early interface sketches, superseded by `hid_bridge/src/boardui/`.
