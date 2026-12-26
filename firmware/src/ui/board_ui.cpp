// Onboard UI implementation for Lichuang SZPI ESP32-S3.
// Display: ST7789 240x320 native, used landscape 320x240, SPI mode 2,
// CS held low via PCA9557 bit0 (only device on this SPI bus).
// Touch: FT6336 @ I2C 0x38, polled. Backlight GPIO42 active-low.
// NOTE: touch axis mapping + panel offsets must be verified on hardware.
#include "board_ui.h"
#include "ui_ble_adapter.h"
#include "ui_font_ascii.h"
#include "ui_font_zh.h"
#include <SPI.h>
#include <Wire.h>
#include <cstring>

namespace board_ui {
namespace {

constexpr int kW = 320, kH = 240;
constexpr int kPinMosi = 40, kPinSck = 41, kPinDc = 39, kPinBl = 42;
constexpr int kPinSda = 1, kPinScl = 2, kPinButton = 0;
constexpr uint8_t kPcaAddr = 0x19, kTouchAddr = 0x38;
constexpr uint32_t kPairWindowMs = 180000;

SPIClass spi(HSPI);
Status g_status;
SemaphoreHandle_t g_mutex = nullptr;
enum Page { kStatus, kPairing, kSlots, kConfirm } g_page = kStatus;
int g_confirm_slot = -2;  // -1 = clear all, >=0 = clear slot
uint32_t g_last_draw = 0;
bool g_dirty = true;

uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}
const uint16_t kBg = rgb(16, 18, 24), kFg = rgb(235, 238, 245),
               kDim = rgb(150, 158, 175), kAccent = rgb(64, 156, 255),
               kGood = rgb(52, 199, 123), kBad = rgb(255, 90, 90),
               kCard = rgb(32, 36, 48);

void lcd_cmd(uint8_t c) {
  digitalWrite(kPinDc, LOW);
  spi.beginTransaction(SPISettings(40000000, MSBFIRST, SPI_MODE2));
  spi.transfer(c);
  spi.endTransaction();
}
void lcd_data(const uint8_t *p, size_t n) {
  digitalWrite(kPinDc, HIGH);
  spi.beginTransaction(SPISettings(40000000, MSBFIRST, SPI_MODE2));
  spi.writeBytes(p, n);
  spi.endTransaction();
}
void lcd_data1(uint8_t v) { lcd_data(&v, 1); }

void set_window(int x, int y, int w, int h) {
  uint8_t buf[4];
  lcd_cmd(0x2A);
  buf[0] = x >> 8; buf[1] = x; buf[2] = (x + w - 1) >> 8; buf[3] = x + w - 1;
  lcd_data(buf, 4);
  lcd_cmd(0x2B);
  buf[0] = y >> 8; buf[1] = y; buf[2] = (y + h - 1) >> 8; buf[3] = y + h - 1;
  lcd_data(buf, 4);
  lcd_cmd(0x2C);
}

void fill_rect(int x, int y, int w, int h, uint16_t color) {
  if (w <= 0 || h <= 0) return;
  set_window(x, y, w, h);
  static uint16_t line[320];
  for (int i = 0; i < w; i++) line[i] = (color >> 8) | (color << 8);
  digitalWrite(kPinDc, HIGH);
  spi.beginTransaction(SPISettings(40000000, MSBFIRST, SPI_MODE2));
  for (int row = 0; row < h; row++)
    spi.writeBytes(reinterpret_cast<uint8_t *>(line), w * 2);
  spi.endTransaction();
}

void draw_glyph(int x, int y, const uint8_t *g, int gw, int gh, int stride,
                uint16_t color, int scale) {
  for (int row = 0; row < gh; row++)
    for (int col = 0; col < gw; col++)
      if (g[row * stride + col / 8] & (0x80 >> (col % 8)))
        fill_rect(x + col * scale, y + row * scale, scale, scale, color);
}

// UTF-8 aware: CJK glyphs from kUiGlyphChars, ASCII from kUiAsciiGlyphs.
int text_width(const char *s, int scale) {
  int w = 0;
  while (*s) {
    uint8_t c = *s;
    if (c < 0x80) { w += 9 * scale; s++; }
    else if ((c & 0xE0) == 0xC0) { w += 9 * scale; s += 2; }
    else { w += 22 * scale; s += 3; }
  }
  return w;
}

void draw_text(int x, int y, const char *s, uint16_t color, int scale = 1) {
  while (*s) {
    uint8_t c = static_cast<uint8_t>(*s);
    if (c < 0x80) {
      if (c >= 0x20 && c < 0x7F)
        draw_glyph(x, y + 3 * scale, kUiAsciiGlyphs[c - 0x20], 8, 14, 2, color, scale);
      x += 9 * scale; s++;
    } else if ((c & 0xF0) == 0xE0) {
      // find glyph by matching the 3-byte sequence in kUiGlyphChars
      const char *p = kUiGlyphChars;
      int idx = 0;
      while (*p) {
        if (memcmp(p, s, 3) == 0) break;
        p += 3; idx++;
      }
      if (*p) draw_glyph(x, y, kUiGlyphs[idx], 20, 20, 3, color, scale);
      x += 22 * scale; s += 3;
    } else {
      x += 9 * scale; s += ((c & 0xE0) == 0xC0) ? 2 : 1;
    }
  }
}

struct Button { int x, y, w, h; const char *label; int id; };
Button g_buttons[10];
int g_button_count = 0;

void draw_button(int x, int y, int w, int h, const char *label, int id,
                 uint16_t bg = kAccent) {
  fill_rect(x, y, w, h, bg);
  int tw = text_width(label, 1);
  draw_text(x + (w - tw) / 2, y + (h - 20) / 2, label, kFg);
  if (g_button_count < 10) g_buttons[g_button_count++] = {x, y, w, h, label, id};
}

void dot(int x, int y, bool on) {
  fill_rect(x, y + 6, 8, 8, on ? kGood : kBad);
}

void draw_status_page(const Status &st) {
  fill_rect(0, 0, kW, kH, kBg);
  char buf[64];
  snprintf(buf, sizeof(buf), "%s  fw %s", st.ble_name[0] ? st.ble_name : "ESP32 Agent",
           st.fw_version);
  draw_text(12, 8, buf, kFg);
  int y = 40;
  dot(12, y, st.hid_connected);
  draw_text(28, y, "手机 HID", kFg);
  draw_text(180, y, st.hid_connected ? "已连接" : "未连接",
            st.hid_connected ? kGood : kDim);
  y += 28;
  dot(12, y, st.cli_connected);
  draw_text(28, y, "电脑 CLI", kFg);
  draw_text(180, y, st.cli_connected ? st.cli_via : "未连接",
            st.cli_connected ? kGood : kDim);
  y += 28;
  dot(12, y, st.wifi_connected);
  draw_text(28, y, "Wi-Fi", kFg);
  draw_text(180, y, st.wifi_connected ? st.ip : "未连接",
            st.wifi_connected ? kGood : kDim);
  y += 28;
  dot(12, y, st.airplay > 0);
  draw_text(28, y, "AirPlay", kFg);
  draw_text(180, y, st.airplay == 2 ? "正在" : (st.airplay == 1 ? "已连接" : "未连接"),
            st.airplay ? kGood : kDim);
  g_button_count = 0;
  draw_button(12, 168, 140, 56, "配对新手机", 1);
  draw_button(168, 168, 140, 56, "切换手机", 2, kCard);
}

void draw_pairing_page(const Status &st) {
  fill_rect(0, 0, kW, kH, kBg);
  draw_text(12, 10, "配对新手机", kFg, 1);
  char buf[80];
  snprintf(buf, sizeof(buf), "蓝牙名: %s", st.ble_name);
  draw_text(12, 48, buf, kFg);
  draw_text(12, 78, "手机: 设置-辅助功能-触控", kDim);
  draw_text(12, 104, "辅助触控-设备-蓝牙设备", kDim);
  uint32_t left = ui_ble::pairing_left_ms() / 1000;
  snprintf(buf, sizeof(buf), "%u", (unsigned)left);
  draw_text(12, 134, "倒计时", kFg);
  draw_text(110, 134, buf, kAccent);
  draw_text(160, 134, "秒", kFg);
  g_button_count = 0;
  draw_button(90, 176, 140, 48, "取消", 3, kCard);
}

void draw_slots_page(const Status &st) {
  fill_rect(0, 0, kW, kH, kBg);
  draw_text(12, 8, "切换手机", kFg);
  g_button_count = 0;
  for (int i = 0; i < 4; i++) {
    int y = 38 + i * 40;
    const SlotInfo &s = st.slots[i];
    fill_rect(12, y, 296, 34, s.current ? rgb(28, 58, 44) : kCard);
    char buf[48];
    snprintf(buf, sizeof(buf), "%d %s", i + 1,
             s.bonded ? (s.name[0] ? s.name : "手机") : "未配对");
    draw_text(20, y + 7, buf, s.bonded ? kFg : kDim);
    if (s.connected) draw_text(210, y + 7, "已连接", kGood);
    else if (s.bonded) draw_text(210, y + 7, "切换", kAccent);
    if (s.bonded && g_button_count < 10)
      g_buttons[g_button_count++] = {12, y, 220, 34, "", 10 + i};
    if (s.bonded)
      draw_button(244, y + 2, 60, 30, "清除", 20 + i, rgb(90, 40, 40));
  }
  draw_button(12, 202, 90, 32, "返回", 4, kCard);
  draw_button(218, 202, 90, 32, "清除全部", 5, rgb(90, 40, 40));
}

void draw_confirm_page() {
  fill_rect(0, 0, kW, kH, kBg);
  draw_text(60, 60, g_confirm_slot < 0 ? "清除全部配对?" : "清除此手机配对?", kFg);
  g_button_count = 0;
  draw_button(30, 130, 110, 52, "确认", 6, rgb(160, 50, 50));
  draw_button(180, 130, 110, 52, "取消", 7, kCard);
}

bool read_touch(int &tx, int &ty) {
  Wire.beginTransmission(kTouchAddr);
  Wire.write(0x02);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)kTouchAddr, 5) != 5) return false;
  uint8_t n = Wire.read() & 0x0F;
  uint8_t xh = Wire.read(), xl = Wire.read(), yh = Wire.read(), yl = Wire.read();
  if (n == 0) return false;
  int raw_x = ((xh & 0x0F) << 8) | xl;   // 0..239 native portrait
  int raw_y = ((yh & 0x0F) << 8) | yl;   // 0..319
  tx = raw_y;                            // landscape mapping, verify on HW
  ty = 239 - raw_x;
  return true;
}

void on_tap(int id) {
  switch (id) {
    case 1:  // pair: open window NOW, no reboot
      if (ui_ble::open_pairing(kPairWindowMs)) g_page = kPairing;
      break;
    case 2: g_page = kSlots; break;
    case 3: ui_ble::close_pairing(); g_page = kStatus; break;
    case 4: g_page = kStatus; break;
    case 5: g_confirm_slot = -1; g_page = kConfirm; break;
    case 6:
      if (g_confirm_slot < 0) ui_ble::clear_all_bonds();
      else ui_ble::clear_slot(g_confirm_slot);
      g_page = kSlots;
      break;
    case 7: g_page = kSlots; break;
    default:
      if (id >= 10 && id < 14) { ui_ble::switch_to_slot(id - 10); g_page = kStatus; }
      else if (id >= 20 && id < 24) { g_confirm_slot = id - 20; g_page = kConfirm; }
      break;
  }
  g_dirty = true;
}

void ui_task(void *) {
  bool was_touched = false;
  uint32_t btn_down_at = 0;
  for (;;) {
    int tx, ty;
    bool touched = read_touch(tx, ty);
    if (touched && !was_touched) {
      for (int i = 0; i < g_button_count; i++) {
        const Button &b = g_buttons[i];
        if (tx >= b.x && tx < b.x + b.w && ty >= b.y && ty < b.y + b.h) {
          on_tap(b.id);
          break;
        }
      }
    }
    was_touched = touched;
    // BOOT long-press = pairing fallback
    if (digitalRead(kPinButton) == LOW) {
      if (!btn_down_at) btn_down_at = millis();
      else if (millis() - btn_down_at > 1500 && g_page != kPairing) {
        if (ui_ble::open_pairing(kPairWindowMs)) { g_page = kPairing; g_dirty = true; }
        btn_down_at = millis();
      }
    } else btn_down_at = 0;

    if (g_page == kPairing && !ui_ble::pairing_open()) {
      g_page = kStatus;  // paired, timed out, or cancelled elsewhere
      g_dirty = true;
    }
    uint32_t now = millis();
    if (g_dirty || now - g_last_draw > 500) {
      Status st;
      xSemaphoreTake(g_mutex, portMAX_DELAY);
      st = g_status;
      xSemaphoreGive(g_mutex);
      switch (g_page) {
        case kStatus: draw_status_page(st); break;
        case kPairing: draw_pairing_page(st); break;
        case kSlots: draw_slots_page(st); break;
        case kConfirm: draw_confirm_page(); break;
      }
      g_last_draw = now;
      g_dirty = false;
    }
    vTaskDelay(pdMS_TO_TICKS(30));
  }
}

bool pca_write(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(kPcaAddr);
  Wire.write(reg); Wire.write(val);
  return Wire.endTransmission() == 0;
}

}  // namespace

bool begin() {
  g_mutex = xSemaphoreCreateMutex();
  Wire.begin(kPinSda, kPinScl, 100000);
  // PCA9557: IO0/1/2 outputs (LCD_CS, PA_EN, DVP_PWDN); CS low = LCD selected,
  // PA_EN low = amp off, DVP_PWDN high = camera off.
  if (!pca_write(0x03, 0xF8)) return false;
  if (!pca_write(0x01, 0x04)) return false;
  pinMode(kPinDc, OUTPUT);
  pinMode(kPinBl, OUTPUT);
  digitalWrite(kPinBl, HIGH);  // backlight off (active-low) during init
  pinMode(kPinButton, INPUT_PULLUP);
  spi.begin(kPinSck, -1, kPinMosi, -1);
  lcd_cmd(0x01); delay(120);          // SWRESET
  lcd_cmd(0x11); delay(120);          // SLPOUT
  lcd_cmd(0x3A); lcd_data1(0x55);     // COLMOD 16bpp
  lcd_cmd(0x36); lcd_data1(0x60);     // MADCTL landscape (MV|MX), verify on HW
  lcd_cmd(0x21);                      // INVON (IPS panel)
  lcd_cmd(0x13);                      // NORON
  lcd_cmd(0x29);                      // DISPON
  fill_rect(0, 0, kW, kH, kBg);
  digitalWrite(kPinBl, LOW);          // backlight on
  xTaskCreatePinnedToCore(ui_task, "board_ui", 6144, nullptr, 1, nullptr, 0);
  return true;
}

void set_status(const Status &s) {
  if (!g_mutex) return;
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  g_status = s;
  xSemaphoreGive(g_mutex);
  g_dirty = true;
}

void open_pairing_page() {
  if (ui_ble::open_pairing(kPairWindowMs)) { g_page = kPairing; g_dirty = true; }
}

}  // namespace board_ui
