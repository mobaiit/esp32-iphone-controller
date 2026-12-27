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
#include <Preferences.h>
#include <esp_task_wdt.h>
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
// Pages: status and control are separate panels (user requirement).
// Status only shows state; every operation lives on the control panel
// or a flow page (pairing / slots / confirm / net / result) reached
// from it. Result pages close the loop on each flow: success, timeout
// and cancel each say what happened and what to do next.
enum Page { kStatus, kControl, kPairing, kPairDetail, kSlots, kConfirm, kNet, kResult, kStandby } g_page = kStatus;
int g_pair_kind = 1;  // 1 phone, 2 computer (pairing page wording)
int g_confirm_slot = -2;  // -1 = clear all, -3 = disconnect current, >=0 = clear slot
// Result page model: title/body are static strings, retry reopens the
// same flow (pair kind / provisioning), auto_ms > 0 returns by itself.
const char *g_result_title = "";
const char *g_result_body = "";
int g_result_retry = 0;        // 0 none, 1 pair phone, 2 pair computer, 3 provisioning
uint32_t g_result_until = 0;   // auto-return deadline, 0 = wait for tap
Page g_result_back = kStatus;  // where 返回/自动返回 goes
bool g_result_good = false;
uint32_t g_tap_lock_until = 0;  // debounce: one tap, one action
int g_slot_page = 0;       // slots page: 4 rows per page, tap < > to scroll
uint32_t g_last_draw = 0;
uint32_t g_last_active = 0;  // last touch/button/page activity (idle dim)
bool g_dimmed = false;       // standby page: backlight at 25%
bool g_screen_off = false;   // backlight 0% after 120 s idle / 立即休眠
Page g_standby_return = kStatus;  // page to restore on wake / standby exit
int g_standby_left_drawn = -1;
int g_brightness = 100;  // user brightness %, persisted in NVS
bool g_bright_dirty = false;  // swipe changed it, save on release
bool g_dirty = true;
bool g_full = true;  // next paint is a full page (entry/rotation)

uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}
// Restrained palette: soft neutrals, one muted accent, no neon.
const uint16_t kBg = rgb(18, 19, 23), kFg = rgb(232, 234, 238),
               kDim = rgb(148, 152, 163), kAccent = rgb(72, 122, 190),
               kGood = rgb(96, 168, 128), kBad = rgb(190, 96, 96),
               kCard = rgb(34, 36, 43), kLine = rgb(46, 49, 58),
               kDanger = rgb(122, 58, 58), kCurrent = rgb(30, 48, 40);

// Backlight: official LCKFB examples drive GPIO42 with inverted 5 kHz
// LEDC PWM (bsp_display_brightness_init, duty = max*(1-brightness)).
// We were plain digital on/off; PWM lets us idle-dim instead of burning
// full brightness 24/7. pct 0..100.
// 20 kHz / 10-bit (official example is 5 kHz / 8-bit): finer low-end
// steps and no visible PWM shimmer while swiping.
void backlight_pct(int pct) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  ledcWrite(kPinBl, 1023 - (pct * 1023) / 100);
}
// Ramp toward the target in the UI task instead of jumping with every
// noisy touch sample -- direct jumps read as flicker while swiping.
int g_bl_target = 100, g_bl_current = 100;
void apply_backlight() {
  if (g_screen_off) g_bl_target = 0;
  else if (g_dimmed) g_bl_target = g_brightness / 4 < 5 ? 5 : g_brightness / 4;
  else g_bl_target = g_brightness;
}
void backlight_ramp() {
  if (g_bl_current == g_bl_target) return;
  int step = g_bl_target - g_bl_current;
  if (step > 3) step = 3;
  if (step < -3) step = -3;
  g_bl_current += step;
  backlight_pct(g_bl_current);
}
void save_brightness() {
  Preferences pr;
  if (pr.begin("boardui", false)) { pr.putUChar("bright", g_brightness); pr.end(); }
}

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
  // Batch horizontal runs: one SPI window per run instead of per pixel.
  for (int row = 0; row < gh; row++) {
    int col = 0;
    while (col < gw) {
      if (!(g[row * stride + col / 8] & (0x80 >> (col % 8)))) { col++; continue; }
      int start = col;
      while (col < gw && (g[row * stride + col / 8] & (0x80 >> (col % 8)))) col++;
      fill_rect(x + start * scale, y + row * scale, (col - start) * scale, scale, color);
    }
  }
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
      else {  // unknown CJK (e.g. in a phone name): hollow box, not a blank
        fill_rect(x + 2 * scale, y + 2 * scale, 16 * scale, scale, color);
        fill_rect(x + 2 * scale, y + 17 * scale, 16 * scale, scale, color);
        fill_rect(x + 2 * scale, y + 2 * scale, scale, 16 * scale, color);
        fill_rect(x + 17 * scale, y + 2 * scale, scale, 16 * scale, color);
      }
      x += 22 * scale; s += 3;
    } else {
      x += 9 * scale; s += ((c & 0xE0) == 0xC0) ? 2 : 1;
    }
  }
}

// Visual width without the trailing advance gap (for centering/right-align).
int text_vwidth(const char *s, int scale = 1) {
  int w = text_width(s, scale);
  if (w && scale) w -= ((uint8_t)s[strlen(s) - 1] >= 0x80 ? 2 : 1) * scale;
  return w;
}
void draw_text_center(int cx, int y, const char *s, uint16_t color, int scale = 1) {
  draw_text(cx - text_vwidth(s, scale) / 2, y, s, color, scale);
}
void draw_text_right(int xr, int y, const char *s, uint16_t color) {
  draw_text(xr - text_vwidth(s), y, s, color);
}
// Rounded rect: fill, then cut 3px corners back to the backdrop colour.
void fill_round(int x, int y, int w, int h, uint16_t color, uint16_t corner = kBg) {
  fill_rect(x, y, w, h, color);
  const int c[3] = {3, 2, 1};
  for (int i = 0; i < 3; i++) {
    fill_rect(x, y + i, c[i], 1, corner);
    fill_rect(x + w - c[i], y + i, c[i], 1, corner);
    fill_rect(x, y + h - 1 - i, c[i], 1, corner);
    fill_rect(x + w - c[i], y + h - 1 - i, c[i], 1, corner);
  }
}
void divider(int y) { fill_rect(16, y, kW - 32, 1, kLine); }
// Copy src into dst, truncating with ".." so it fits maxw pixels.
void fit_text(char *dst, size_t cap, const char *src, int maxw) {
  snprintf(dst, cap, "%s", src);
  while (text_vwidth(dst) > maxw && strlen(dst) > 2) {
    size_t n = strlen(dst);
    // drop last UTF-8 char, then append ".."
    size_t cut = n - 1;
    while (cut > 0 && ((uint8_t)dst[cut] & 0xC0) == 0x80) cut--;
    if (cut + 3 >= cap) break;
    strcpy(dst + cut, "..");
    if (text_vwidth(dst) <= maxw) break;
    dst[cut] = 0;
  }
}

struct Button { int x, y, w, h; const char *label; int id; };
Button g_buttons[16];
int g_button_count = 0;

void add_button(int x, int y, int w, int h, const char *label, int id) {
  if (g_button_count < 16) g_buttons[g_button_count++] = {x, y, w, h, label, id};
}
void paint_button(int x, int y, int w, int h, const char *label,
                  uint16_t bg = kAccent, uint16_t corner = kBg) {
  fill_round(x, y, w, h, bg, corner);
  draw_text_center(x + w / 2, y + (h - 20) / 2, label, kFg);
}
void draw_button(int x, int y, int w, int h, const char *label, int id,
                 uint16_t bg = kAccent) {
  paint_button(x, y, w, h, label, bg);
  add_button(x, y, w, h, label, id);
}

void dot(int x, int y, bool on) {
  fill_round(x, y + 6, 8, 8, on ? kGood : kLine);
}

// Partial-refresh field: clear only this field's rect, then draw text.
void draw_field(int x, int y, int w, const char *s, uint16_t color,
                uint16_t bg = kBg) {
  fill_rect(x, y, w, 20, bg);
  draw_text(x, y, s, color);
}

// Partial refresh: full=true paints static chrome once on page entry /
// rotation; full=false repaints only fields whose value changed.
Status g_drawn;
bool g_drawn_valid = false;
int g_pair_left_drawn = -1;
char g_pair_name_drawn[40] = {0};
int g_confirm_drawn = -99;
char g_net_state_drawn[48] = {0};
uint32_t g_net_entered = 0;
bool g_net_was_connected = false;  // success only on a fresh join

// Brightness hint overlay while swiping (partial repaint of centre box).
uint32_t g_hint_until = 0;
int g_hint_drawn = -1;
uint32_t g_hint_painted_at = 0;
void draw_bright_hint() {
  if (g_hint_drawn == g_brightness) return;
  // Throttle: touch fires every 10 ms; repainting the whole card that
  // often is what flickered. Card once, then only number + bar delta.
  if (g_hint_drawn >= 0 && millis() - g_hint_painted_at < 40) return;
  g_hint_painted_at = millis();
  char buf[24];
  snprintf(buf, sizeof(buf), "亮度 %d%%", g_brightness);
  if (g_hint_drawn < 0) {
    fill_round(100, 92, 120, 56, kCard);
    draw_text_center(160, 110, buf, kFg);
    fill_round(116, 136, 88, 5, kLine, kCard);
    fill_round(116, 136, 88 * g_brightness / 100, 5, kAccent, kCard);
  } else {
    fill_rect(116, 106, 88, 24, kCard);
    draw_text_center(160, 110, buf, kFg);
    int was = 88 * g_hint_drawn / 100, now = 88 * g_brightness / 100;
    if (now > was) fill_rect(116 + was, 136, now - was, 5, kAccent);
    else if (now < was) fill_rect(116 + now, 136, was - now, 5, kLine);
  }
  g_hint_drawn = g_brightness;
}


// Top tab bar shared by the two panels: 状态 | 控制, fw at the right.
// Tabs are navigation only; status content never carries operations
// and the control panel never carries status rows.
void draw_tabs(bool control_active, const Status &st) {
  paint_button(16, 8, 84, 32, "状态", control_active ? kCard : kAccent);
  paint_button(108, 8, 84, 32, "控制", control_active ? kAccent : kCard);
  char fw[24];
  snprintf(fw, sizeof(fw), "fw %s", st.fw_version);
  draw_text_right(304, 14, fw, kDim);
  divider(48);
}
void add_tab_buttons() {
  add_button(16, 8, 84, 32, "状态", 21);
  add_button(108, 8, 84, 32, "控制", 20);
}

// One connection state per device, same wording on every page:
// 未连接 / 等待配对 / 已连接. "Paired" is not a display state; which
// device is paired lives only on the pairing detail page.
const char *link_state(bool connected, int kind, const Status &st) {
  if (st.pair_outcome == 1 && st.pair_kind == kind) return "等待配对";
  return connected ? "已连接" : "未连接";
}
bool link_waiting(int kind, const Status &st) {
  return st.pair_outcome == 1 && st.pair_kind == kind;
}

void draw_status_page(const Status &st, bool full) {
  char buf[64];
  if (full) {
    fill_rect(0, 0, kW, kH, kBg);
    draw_tabs(false, st);
    const char *labels[4] = {"手机 HID", "电脑 CLI", "Wi-Fi", "AirPlay"};
    for (int i = 0; i < 4; i++) draw_text(34, 88 + i * 30, labels[i], kFg);
    g_button_count = 0;
    add_tab_buttons();
    g_drawn_valid = false;
    g_pair_name_drawn[0] = 0;
  }
  // Board identity line under the tabs.
  fit_text(buf, sizeof(buf), st.ble_name[0] ? st.ble_name : "ESP32 Agent", 288);
  if (strcmp(buf, g_pair_name_drawn) != 0) {
    fill_rect(16, 54, 288, 22, kBg);
    draw_text(16, 55, buf, kFg);
    strncpy(g_pair_name_drawn, buf, sizeof(g_pair_name_drawn) - 1);
  }
  struct Row { bool on; const char *val; bool good; };
  Row rows[4] = {
    {st.hid_connected || link_waiting(1, st), link_state(st.hid_connected, 1, st), st.hid_connected},
    {st.cli_connected || link_waiting(2, st), link_state(st.cli_connected, 2, st), st.cli_connected},
    {st.wifi_connected, st.wifi_connected ? st.ip
                        : (strcmp(st.wifi_mode, "ap") == 0 ? "热点" : "未连接"),
     st.wifi_connected},
    {st.airplay > 0, st.airplay == 2 ? "投屏中" : (st.airplay == 1 ? "已连接" : "未连接"),
     st.airplay > 0},
  };
  bool prev_on[4] = {g_drawn.hid_connected || link_waiting(1, g_drawn),
                     g_drawn.cli_connected || link_waiting(2, g_drawn),
                     g_drawn.wifi_connected, g_drawn.airplay > 0};
  char prev_val[4][24];
  snprintf(prev_val[0], 24, "%s", link_state(g_drawn.hid_connected, 1, g_drawn));
  snprintf(prev_val[1], 24, "%s", link_state(g_drawn.cli_connected, 2, g_drawn));
  snprintf(prev_val[2], 24, "%s", g_drawn.wifi_connected ? g_drawn.ip
                        : (strcmp(g_drawn.wifi_mode, "ap") == 0 ? "热点" : "未连接"));
  snprintf(prev_val[3], 24, "%s",
           g_drawn.airplay == 2 ? "投屏中" : (g_drawn.airplay == 1 ? "已连接" : "未连接"));
  for (int i = 0; i < 4; i++) {
    int y = 88 + i * 30;
    if (!g_drawn_valid || rows[i].on != prev_on[i]) dot(16, y, rows[i].on);
    if (!g_drawn_valid || strcmp(rows[i].val, prev_val[i]) != 0) {
      char val[24];
      fit_text(val, sizeof(val), rows[i].val, 154);
      fill_rect(150, y, 154, 20, kBg);
      draw_text_right(304, y, val, rows[i].good ? kGood : kDim);
    }
  }
  g_drawn = st;
  g_drawn_valid = true;
}

// Control panel: operations only, big targets, one tap one action.
// No status rows here (user 2026-12-26): phone/computer state lives on
// the status panel; buttons fill the space under the tabs.
void draw_control_page(const Status &st, bool full) {
  if (!full) return;
  fill_rect(0, 0, kW, kH, kBg);
  draw_tabs(true, st);
  g_button_count = 0;
  add_tab_buttons();
  draw_button(16, 60, 140, 50, "配对手机", 1);
  draw_button(164, 60, 140, 50, "配对电脑", 10, kCard);
  draw_button(16, 118, 140, 50, "切换手机", 2, kCard);
  draw_button(164, 118, 140, 50, "配网", 8, kCard);
  draw_button(16, 176, 140, 48, "断开手机", 11, kCard);
  draw_button(164, 176, 140, 48, "清除电脑配对", 12, kDanger);
}

// Standby page (60-120 s idle, backlight 25%): sleep countdown and an
// immediate-sleep button only -- no connection state here (user call).
// Countdown repaints only its number rect, once per second.
int standby_left_s() {
  uint32_t idle_s = (millis() - g_last_active) / 1000;
  int left = 120 - (int)idle_s;
  if (left > 60) left = 60;
  if (left < 0) left = 0;
  return left;
}
void draw_standby_page(bool full) {
  if (full) {
    fill_rect(0, 0, kW, kH, kBg);
    draw_text_center(160, 56, "待机", kFg);
    draw_text_center(160, 88, "休眠倒计时", kDim);
    g_button_count = 0;
    draw_button(90, 156, 140, 48, "立即休眠", 40);
    g_standby_left_drawn = -1;
  }
  int left = standby_left_s();
  if (left != g_standby_left_drawn) {
    char buf[24];
    snprintf(buf, sizeof(buf), "%d 秒", left);
    fill_rect(110, 116, 100, 24, kBg);
    draw_text_center(160, 118, buf, kFg);
    g_standby_left_drawn = left;
  }
}

// Result page: every flow ends here (or auto-returns from here), so the
// user always sees success / timeout / cancel plus the next step.
void draw_result_page(bool full) {
  if (!full) return;
  fill_rect(0, 0, kW, kH, kBg);
  dot(16, 64, g_result_good);
  draw_text(34, 64, g_result_title, g_result_good ? kGood : kFg);
  divider(98);
  char buf[80];
  fit_text(buf, sizeof(buf), g_result_body, 288);
  draw_text(16, 112, buf, kDim);
  g_button_count = 0;
  const char *back_label = g_result_back == kControl ? "返回控制"
                           : g_result_back == kSlots ? "切换手机" : "返回状态";
  if (g_result_retry) {
    draw_button(16, 184, 140, 44, "再试一次", 22);
    draw_button(164, 184, 140, 44, back_label, 4, kCard);
  } else {
    draw_button(90, 184, 140, 44, back_label, 4, kCard);
  }
}
void show_result(const char *title, const char *body, bool good,
                 int retry = 0, uint32_t auto_ms = 0, Page back = kStatus) {
  g_result_title = title;
  g_result_body = body;
  g_result_good = good;
  g_result_retry = retry;
  g_result_back = back;
  g_result_until = auto_ms ? millis() + auto_ms : 0;
  g_page = kResult;
  g_dirty = true;
  g_full = true;
  char line[96];
  snprintf(line, sizeof(line), "result %s", title);
  ui_ble::log_line(line);
}

void draw_pairing_page(const Status &st, bool full) {
  char buf[80];
  if (full) {
    fill_rect(0, 0, kW, kH, kBg);
    draw_text(16, 11, g_pair_kind == 2 ? "配对电脑" : "配对新手机", kFg);
    divider(42);
    if (g_pair_kind == 2) {
      draw_text(16, 86, "电脑点连接", kDim);
      draw_text(16, 112, "重新配对换电脑", kDim);
    } else {
      draw_text(16, 86, "手机: 设置-辅助功能-触控", kDim);
      draw_text(16, 112, "辅助触控-设备-蓝牙设备", kDim);
    }
    draw_text_center(160, 138, "等待配对", kAccent);
    g_button_count = 0;
    draw_button(90, 192, 140, 40, "取消", 3, kCard);
    g_pair_left_drawn = -1;
    g_pair_name_drawn[0] = 0;
  }
  snprintf(buf, sizeof(buf), "蓝牙名 %s%s", g_pair_kind == 2 ? "CLI " : "", st.ble_name);
  fit_text(buf, sizeof(buf), buf, 288);
  if (strcmp(buf, g_pair_name_drawn) != 0) {
    fill_rect(16, 52, 288, 22, kBg);
    draw_text(16, 53, buf, kFg);
    strncpy(g_pair_name_drawn, buf, sizeof(g_pair_name_drawn) - 1);
  }
  int left = st.pair_left_s;  // snapshot from the core state machine
  if (left != g_pair_left_drawn) {
    // Big centred countdown, only its rect repaints each second.
    fill_rect(90, 162, 140, 26, kBg);
    snprintf(buf, sizeof(buf), "%d", left);
    int w = text_vwidth(buf, 2) + 6 + text_vwidth("秒");
    int x = 160 - w / 2;
    draw_text(x, 162, buf, kFg, 2);
    draw_text(x + text_vwidth(buf, 2) + 6, 168, "秒", kDim);
    g_pair_left_drawn = left;
  }
}

// Pairing detail: shown first when a device is already paired, so tapping
// 配对手机/配对电脑 never jumps straight into a new pairing window. Shows
// the current device and the one connection state; 重新配对 is explicit,
// 返回控制 leaves the existing pairing untouched.
char g_detail_state_drawn[64] = {0};
void draw_pair_detail_page(const Status &st, bool full) {
  bool computer = g_pair_kind == 2;
  char name[48] = {0};
  int records = 0;
  if (computer) {
    snprintf(name, sizeof(name), "%s", st.cli_paired_label[0] ? st.cli_paired_label : "电脑");
    records = st.cli_paired_count;
  } else {
    const char *cur = nullptr, *first = nullptr;
    for (int i = 0; i < st.slot_count && i < Status::kMaxSlots; i++) {
      if (!st.slots[i].bonded) continue;
      records++;
      if (!first) first = st.slots[i].name;
      if (st.slots[i].current) cur = st.slots[i].name;
    }
    snprintf(name, sizeof(name), "%s", cur ? cur : (first ? first : "手机"));
  }
  if (full) {
    fill_rect(0, 0, kW, kH, kBg);
    draw_text(16, 11, computer ? "配对电脑" : "配对手机", kFg);
    divider(42);
    draw_text(16, 58, computer ? "当前电脑" : "当前手机", kDim);
    char fitted[48];
    fit_text(fitted, sizeof(fitted), name, 288);
    draw_text(16, 86, fitted, kFg);
    char buf[48];
    snprintf(buf, sizeof(buf), "配对记录 %d", records);
    draw_text(16, 146, buf, kDim);
    g_button_count = 0;
    draw_button(16, 184, 140, 44, "重新配对", 32);
    draw_button(164, 184, 140, 44, "返回控制", 24, kCard);
    g_detail_state_drawn[0] = 0;
  }
  // State line, partial refresh only (same wording as every other page).
  char line[64];
  bool connected = computer ? st.cli_connected : st.hid_connected;
  if (computer && connected)
    snprintf(line, sizeof(line), "连接状态 %s %s", link_state(true, 2, st), st.cli_via);
  else
    snprintf(line, sizeof(line), "连接状态 %s", link_state(connected, g_pair_kind, st));
  if (strcmp(line, g_detail_state_drawn) != 0) {
    fill_rect(16, 116, 288, 22, kBg);
    dot(16, 116, connected || link_waiting(g_pair_kind, st));
    draw_text(34, 116, line, connected ? kGood : kDim);
    strncpy(g_detail_state_drawn, line, sizeof(g_detail_state_drawn) - 1);
  }
}

void draw_slots_page(const Status &st, bool full) {
  const int kRows = 4;
  int pages = (st.slot_count + kRows - 1) / kRows;
  if (pages < 1) pages = 1;
  if (g_slot_page >= pages) g_slot_page = pages - 1;
  if (g_slot_page < 0) g_slot_page = 0;
  if (full) {
    fill_rect(0, 0, kW, kH, kBg);
    draw_text(16, 11, "切换手机", kFg);
    if (pages <= 1) draw_text_right(304, 11, "点选目标手机", kDim);
    divider(42);
    g_drawn_valid = false;
  }
  // Page indicator + scroll buttons, repainted only when the page/count changes.
  static int drawn_page = -1, drawn_pages = -1, drawn_count = -1;
  if (full || drawn_page != g_slot_page || drawn_pages != pages || drawn_count != st.slot_count) {
    fill_rect(150, 8, 154, 26, kBg);
    if (pages > 1) {
      char buf[24];
      snprintf(buf, sizeof(buf), "%d/%d", g_slot_page + 1, pages);
      draw_text_right(232, 11, buf, kDim);
      paint_button(240, 8, 30, 26, "<", g_slot_page > 0 ? kCard : kBg);
      paint_button(274, 8, 30, 26, ">", g_slot_page + 1 < pages ? kCard : kBg);
    }
    drawn_page = g_slot_page; drawn_pages = pages; drawn_count = st.slot_count;
    g_drawn_valid = false;  // rows below repaint for the new page
  }
  // Rebuild touch registry silently; paint only changed rows.
  g_button_count = 0;
  if (pages > 1) {
    if (g_slot_page > 0) add_button(240, 8, 30, 26, "<", 30);
    if (g_slot_page + 1 < pages) add_button(274, 8, 30, 26, ">", 31);
  }
  for (int r = 0; r < kRows; r++) {
    int i = g_slot_page * kRows + r;
    int y = 50 + r * 38;
    SlotInfo empty;
    const SlotInfo &s = i < st.slot_count ? st.slots[i] : empty;
    if (i < st.slot_count && s.bonded) add_button(16, y, 224, 34, "", 100 + i);
    if (i < st.slot_count && s.bonded) add_button(248, y + 4, 56, 26, "清除", 200 + i);
    const SlotInfo &o = i < g_drawn.slot_count ? g_drawn.slots[i] : empty;
    bool changed = !g_drawn_valid || s.bonded != o.bonded ||
                   s.connected != o.connected || s.current != o.current ||
                   strcmp(s.name, o.name) != 0;
    if (!changed) continue;
    uint16_t card = s.current ? kCurrent : kCard;
    fill_round(16, y, 288, 34, card);
    char buf[48], name[32];
    fit_text(name, sizeof(name),
             s.bonded ? (s.name[0] ? s.name : "手机") : (i == st.slot_count ? "未配对" : ""), 168);
    if (i <= st.slot_count) snprintf(buf, sizeof(buf), "%d  %s", i + 1, name);
    else buf[0] = 0;
    draw_text(28, y + 7, buf, s.bonded ? kFg : kDim);
    if (s.connected) draw_text_right(236, y + 7, "已连接", kGood);
    else if (s.current) draw_text_right(236, y + 7, "未连接", kDim);
    else if (s.bonded) draw_text_right(236, y + 7, "切换", kAccent);
    if (s.bonded) paint_button(248, y + 4, 56, 26, "清除", kDanger, card);
  }
  // Empty list: the next step is pairing, not clearing. Bottom-right
  // button follows the count; repaint it when emptiness flips.
  static int drawn_empty = -1;
  int empty = st.slot_count == 0 ? 1 : 0;
  if (full || drawn_empty != empty) {
    draw_button(16, 204, 104, 32, "返回控制", 24, kCard);
    if (empty) draw_button(200, 204, 104, 32, "配对手机", 1);
    else draw_button(200, 204, 104, 32, "清除全部", 5, kDanger);
    drawn_empty = empty;
  } else {
    add_button(16, 204, 104, 32, "返回控制", 24);
    if (empty) add_button(200, 204, 104, 32, "配对手机", 1);
    else add_button(200, 204, 104, 32, "清除全部", 5);
  }
  g_drawn = st;
  g_drawn_valid = true;
}

void draw_net_page(const Status &st, bool full) {
  char buf[80];
  if (full) {
    fill_rect(0, 0, kW, kH, kBg);
    draw_text(16, 11, "配网", kFg);
    divider(42);
    g_button_count = 0;
    draw_button(16, 196, 104, 36, "返回状态", 9, kCard);
    g_net_state_drawn[0] = 0;
    if (st.wifi_connected) {
      draw_text(16, 56, "已连接家里 Wi-Fi", kGood);
      snprintf(buf, sizeof(buf), "IP %s", st.ip);
      draw_text(16, 86, buf, kFg);
      draw_text(16, 122, "手机连同一 Wi-Fi", kDim);
      draw_text(16, 148, "镜像选择 ESP32 Agent", kDim);
    } else {
      draw_text(16, 52, "1 手机连热点", kFg);
      snprintf(buf, sizeof(buf), "%s", st.ap_ssid);
      fit_text(buf, sizeof(buf), buf, 288);
      draw_text(32, 78, buf, kAccent);
      draw_text(32, 102, "无密码直接连", kDim);
      draw_text(16, 130, "2 浏览器打开 192.168.4.1", kFg);
      draw_text(32, 154, "填入家里 Wi-Fi 保存", kDim);
    }
  }
  // Live state line only (partial refresh).
  if (st.wifi_connected)
    snprintf(buf, sizeof(buf), "已连接 %s", st.ip);
  else if (strcmp(st.wifi_mode, "ap") == 0)
    snprintf(buf, sizeof(buf), "等待配网");
  else
    snprintf(buf, sizeof(buf), "正在连接");
  if (strcmp(buf, g_net_state_drawn) != 0) {
    fill_rect(120, 202, 184, 22, kBg);
    draw_text_right(304, 204, buf, st.wifi_connected ? kGood : kDim);
    strncpy(g_net_state_drawn, buf, sizeof(g_net_state_drawn) - 1);
    // Mode flipped while on this page: repaint the body once.
    if (!full && st.wifi_connected) draw_net_page(st, true);
  }
}

void draw_confirm_page(bool full) {
  if (!full && g_confirm_drawn == g_confirm_slot) return;
  fill_rect(0, 0, kW, kH, kBg);
  draw_text_center(160, 58, g_confirm_slot == -3 ? "断开当前手机?"
                            : g_confirm_slot == -4 ? "清除电脑配对?"
                            : g_confirm_slot < 0 ? "清除全部配对?" : "清除此手机配对?", kFg);
  draw_text_center(160, 92, g_confirm_slot == -3 ? "配对记录保留"
                            : g_confirm_slot == -4 ? "电脑重新配对" : "配对记录将删除", kDim);
  g_button_count = 0;
  draw_button(24, 140, 128, 48, "确认", 6, g_confirm_slot == -3 ? kAccent : kDanger);
  draw_button(168, 140, 128, 48, "取消", 7, kCard);
  g_confirm_drawn = g_confirm_slot;
}

// Auto-rotation: landscape layout, flips 180 degrees so text stays upright
// whichever long edge is down. QMI8658 accel decides; hysteresis + debounce
// below. IMU axis/sign vs screen must be verified on hardware: if it flips
// the wrong way, negate kImuFlipSign; if it never flips, the gravity axis
// is AX instead of AY (swap in imu_poll).
constexpr int kImuFlipSign = -1;
bool g_flipped = false;
uint8_t g_imu_addr = 0;

bool imu_write(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(g_imu_addr);
  Wire.write(reg); Wire.write(val);
  return Wire.endTransmission() == 0;
}

bool imu_begin() {
  for (uint8_t addr : {0x6A, 0x6B}) {
    Wire.beginTransmission(addr);
    Wire.write(0x00);  // WHO_AM_I
    if (Wire.endTransmission(false) != 0) continue;
    if (Wire.requestFrom((int)addr, 1) != 1) continue;
    if (Wire.read() != 0x05) continue;
    g_imu_addr = addr;
    imu_write(0x60, 0xB0);  // soft reset
    delay(20);
    imu_write(0x02, 0x40);  // CTRL1: address auto-increment, little-endian
    // CTRL2: accel +-8g (4096 LSB/g), ODR 125 Hz. Was 0x23 = 1000 Hz,
    // pointless for a 20 Hz rotation poll; 125 Hz cuts IMU current and
    // sample noise while staying well above the poll rate.
    imu_write(0x03, 0x26);
    imu_write(0x08, 0x01);  // CTRL7: accel only
    delay(20);
    return true;
  }
  return false;
}

// Returns -1/0/+1: desired flip state from gravity, 0 = keep current
// (flat, portrait tilt, or inside the hysteresis band).
int imu_desired_flip() {
  if (!g_imu_addr) return 0;
  Wire.beginTransmission(g_imu_addr);
  Wire.write(0x35);  // AX_L, 6 bytes accel
  if (Wire.endTransmission(false) != 0) return 0;
  if (Wire.requestFrom((int)g_imu_addr, 6) != 6) return 0;
  uint8_t b[6];
  for (int i = 0; i < 6; i++) b[i] = Wire.read();
  int16_t ax = (int16_t)(b[0] | (b[1] << 8));
  int16_t ay = (int16_t)(b[2] | (b[3] << 8));
  // 4096 LSB/g. Decide by in-plane angle, not absolute g: a board held
  // tilted back has <1g in plane, so an absolute 0.5g threshold (plus the
  // old long-axis-dominance guard, which pushed the trigger to ~137
  // degrees of rotation) felt like it only flipped near 180. Now: flip
  // once rotation is ~30 degrees past portrait (|ay| >= 0.55*|ax|), with
  // small absolute floors so a near-flat board doesn't jitter. The ratio
  // band around portrait is the hysteresis.
  // Gravity axis is AX, not AY: on this board the QMI8658 sits rotated
  // (pin-1 dot at chip lower-left per LCKFB wiki ch.5) so its X axis runs
  // along the screen's short (vertical-in-landscape) direction, Y along
  // the long edge. Using AY made the flip depend on which way the board
  // was rotated through portrait instead of final gravity direction.
  // Official LCKFB examples have no auto-rotation: fixed landscape via
  // esp_lcd swap_xy(true)+mirror(true,false) = MADCTL 0x60, same base.
  int v = ax * kImuFlipSign;
  if (abs(v) < 1024) return 0;                 // <0.25g on short axis: flat/edge
  if (abs(ay) + abs(v) < 1434) return 0;       // in-plane gravity <~0.35g
  if (abs(v) * 100 < abs(ay) * 55) return 0;   // still near portrait
  return v > 0 ? 1 : -1;
}

void apply_rotation(bool flipped) {
  g_flipped = flipped;
  lcd_cmd(0x36);
  lcd_data1(flipped ? 0xA0 : 0x60);  // MADCTL MV|MY vs MV|MX (180 flip)
  g_dirty = true;
  g_full = true;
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
  if (g_flipped) {
    tx = 319 - raw_y;
    ty = raw_x;
  } else {
    tx = raw_y;                            // landscape mapping, verify on HW
    ty = 239 - raw_x;
  }
  return true;
}


void open_pairing_flow(int kind) {
  g_pair_kind = kind;
  // Already open (double tap / BOOT): just show the page, never reset
  // the countdown by reopening the window.
  if (ui_ble::pairing_open() || ui_ble::open_pairing(kPairWindowMs, kind))
    g_page = kPairing;
}

bool has_paired(int kind) {
  bool paired = false;
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  if (kind == 2) paired = g_status.cli_paired_count > 0;
  else
    for (int i = 0; i < g_status.slot_count && i < Status::kMaxSlots; i++)
      if (g_status.slots[i].bonded) paired = true;
  xSemaphoreGive(g_mutex);
  return paired;
}

void enter_screen_off() {
  g_screen_off = true;
  apply_backlight();  // ramp to 0%; BLE/Wi-Fi/HID keep running
  ui_ble::log_line("screen off (idle)");
}
void wake_screen() {
  g_screen_off = false;
  g_dimmed = false;
  if (g_page == kStandby) g_page = g_standby_return;
  g_last_active = millis();
  apply_backlight();
  g_dirty = true;
  g_full = true;
}
void exit_standby() {
  g_dimmed = false;
  g_page = g_standby_return;
  g_last_active = millis();
  apply_backlight();
  g_dirty = true;
  g_full = true;
}

void on_tap(int id) {
  g_tap_lock_until = millis() + 350;  // one tap, one action
  switch (id) {
    case 20: g_page = kControl; break;
    case 21: g_page = kStatus; break;
    case 24: g_page = kControl; break;
    case 40: enter_screen_off(); break;  // 立即休眠 on the standby page
    // Already paired: show the current device first, ask about re-pairing.
    // Nothing paired: straight into the waiting window.
    case 1:
      g_pair_kind = 1;
      if (has_paired(1)) g_page = kPairDetail;
      else open_pairing_flow(1);
      break;
    case 10:
      g_pair_kind = 2;
      if (has_paired(2)) g_page = kPairDetail;
      else open_pairing_flow(2);
      break;
    case 32: open_pairing_flow(g_pair_kind); break;  // 重新配对, confirmed on the detail page
    case 2: g_page = kSlots; break;
    case 3:  // cancel pairing: stop waiting, straight back to control;
             // the existing pairing is untouched
      ui_ble::close_pairing();
      g_page = kControl;
      break;
    case 4: g_page = g_result_back; break;
    case 5: g_confirm_slot = -1; g_page = kConfirm; break;
    case 11: {  // disconnect current phone (bond kept)
      bool hid;
      xSemaphoreTake(g_mutex, portMAX_DELAY);
      hid = g_status.hid_connected;
      xSemaphoreGive(g_mutex);
      if (hid) { g_confirm_slot = -3; g_page = kConfirm; }
      else show_result("手机未连接", "先配对手机再断开", false, 1, 0, kControl);
      break;
    }
    case 6:
      if (g_confirm_slot == -4) {
        ui_ble::clear_computers();
        show_result("已清除电脑配对", "点配对电脑重新配对", true, 0, 2500, kControl);
      } else if (g_confirm_slot == -3) {
        ui_ble::disconnect_current();
        show_result("已断开手机", "配对记录保留", true, 0, 2500, kStatus);
      } else if (g_confirm_slot < 0) {
        ui_ble::clear_all_bonds();
        show_result("已清除配对", "全部配对记录已删除", true, 0, 2500, kSlots);
      } else if (ui_ble::clear_slot(g_confirm_slot)) {
        show_result("已清除配对", "此手机配对记录已删除", true, 0, 2500, kSlots);
      } else {
        show_result("清除失败", "此手机记录不存在", false, 0, 2500, kSlots);
      }
      break;
    case 12: g_confirm_slot = -4; g_page = kConfirm; break;
    case 7: g_page = (g_confirm_slot == -3 || g_confirm_slot == -4) ? kControl : kSlots; break;
    case 8: {
      xSemaphoreTake(g_mutex, portMAX_DELAY);
      g_net_was_connected = g_status.wifi_connected;
      xSemaphoreGive(g_mutex);
      ui_ble::open_provisioning(); g_net_entered = millis(); g_page = kNet;
      break;
    }
    case 9: ui_ble::close_provisioning(); g_page = kStatus; break;
    case 22:  // retry the flow that just timed out / was cancelled
      if (g_result_retry == 3) {
        ui_ble::open_provisioning(); g_net_entered = millis(); g_page = kNet;
      } else if (g_result_retry == 1 || g_result_retry == 2) {
        open_pairing_flow(g_result_retry);
      }
      break;
    default:
      if (id == 30) { if (g_slot_page > 0) g_slot_page--; }
      else if (id == 31) { g_slot_page++; }
      else if (id >= 100 && id < 100 + Status::kMaxSlots) {
        if (ui_ble::switch_to_slot(id - 100))
          show_result("正在切换", "等待手机连接", true, 0, 3000, kStatus);
        else
          show_result("切换失败", "此手机未配对", false, 0, 2500, kSlots);
      }
      else if (id >= 200 && id < 200 + Status::kMaxSlots) { g_confirm_slot = id - 200; g_page = kConfirm; }
      break;
  }
  g_dirty = true;
  g_full = true;
}

void ui_task(void *) {
  bool was_touched = false;
  int touch_x0 = 0, touch_y0 = 0, bright0 = 100, pending_btn = -1;
  // Pending tap identity: button id + page + rect at press time. The
  // registry is rebuilt on redraws, so an index alone could fire a
  // different button if slots changed under the finger.
  int pending_id = -1, last_tx = 0, last_ty = 0;
  Page pending_page = kStatus;
  Button pending_rect{};
  bool swiping = false;       // brightness gesture armed (long press) and sliding
  bool bright_blocked = false;  // finger moved before the long press: not a brightness gesture
  uint32_t touch_down_at = 0;
  bool touch_consumed = false;  // wake tap: swallow until release
  uint32_t btn_down_at = 0;
  bool btn_consumed = false;    // BOOT press that woke the screen
  bool btn_fired = false;       // BOOT long-press already opened pairing
  uint32_t imu_at = 0;
  int imu_candidate = 0, imu_stable = 0;
  uint32_t stack_check_at = 0;
  // The screen is this board's primary interface: subscribe the UI task
  // to the task watchdog (same 8 s config as loop) so a hung SPI/I2C
  // transaction reboots into a working screen instead of a frozen one.
  esp_task_wdt_add(nullptr);
  for (;;) {
    esp_task_wdt_reset();
    if (millis() - stack_check_at > 60000) {
      stack_check_at = millis();
      unsigned left = (unsigned)uxTaskGetStackHighWaterMark(nullptr);
      if (left < 1024) {
        char line[64];
        snprintf(line, sizeof(line), "stack low: %u bytes left", left);
        ui_ble::log_line(line);
      }
    }
    // Auto-rotation poll: 20 Hz, need 3 stable samples (~100 ms from
    // first to last) to flip; angle hysteresis above prevents jitter.
    if (millis() - imu_at >= 50) {
      imu_at = millis();
      int want = imu_desired_flip();
      bool want_flipped = want > 0;
      if (want != 0 && want_flipped != g_flipped) {
        if (want == imu_candidate) {
          if (++imu_stable >= 3) { apply_rotation(want_flipped); imu_stable = 0; }
        } else { imu_candidate = want; imu_stable = 1; }
      } else { imu_candidate = 0; imu_stable = 0; }
    }
    int tx, ty;
    bool touched = read_touch(tx, ty);
    if (touched) { last_tx = tx; last_ty = ty; }
    // Idle standby: 60 s without touch on status/control/slots enters
    // the standby page at 25% backlight; 120 s (or 立即休眠) drops the
    // backlight to 0%. Pairing/provisioning/confirm/detail/result pages
    // never standby. Wake tap / BOOT press only wakes, never presses.
    bool dimmable = (g_page == kStatus || g_page == kControl || g_page == kSlots);
    if (g_screen_off) {
      if (touched && !was_touched) {
        wake_screen();
        touch_consumed = true;
      }
    } else if (g_page == kStandby) {
      if (!touched && millis() - g_last_active >= 120000) enter_screen_off();
    } else if (dimmable) {
      if (touched) g_last_active = millis();
      else if (millis() - g_last_active >= 60000) {
        g_standby_return = g_page;
        g_page = kStandby;
        g_dimmed = true;
        g_standby_left_drawn = -1;
        apply_backlight();
        g_dirty = true;
        g_full = true;
      }
    } else {
      // Exempt page: keep the idle timer fresh so returning to a
      // dimmable page does not instantly standby/black out.
      g_last_active = millis();
      if (g_dimmed) { g_dimmed = false; apply_backlight(); }
    }
    // Brightness: press and hold still for ~0.6 s first, then slide up/down
    // (up brighter, down dimmer), on the status/control/slots pages. A plain
    // swipe or tap never touches brightness -- the old swipe-anywhere version
    // was far too easy to trigger by accident. Buttons fire on release, so
    // holding on a button arms brightness instead of pressing it.
    auto cancel_pending = [&]() {
      if (pending_btn >= 0 && pending_btn < g_button_count) {
        const Button &b = g_buttons[pending_btn];
        if (b.label && b.label[0])
          paint_button(b.x, b.y, b.w, b.h, b.label,
                       (b.id == 1 || b.id == 32 || b.id == 40) ? kAccent
                       : (b.id == 5 || b.id == 12 || b.id >= 200) ? kDanger : kCard);
        else
          fill_rect(b.x, b.y, b.w, 3, kCard);
      }
      pending_btn = -1;
      pending_id = -1;
    };
    if (touched && !was_touched && !touch_consumed) {
      touch_x0 = tx; touch_y0 = ty; bright0 = g_brightness;
      touch_down_at = millis();
      swiping = false; bright_blocked = false; pending_btn = -1; pending_id = -1;
      for (int i = 0; i < g_button_count; i++) {
        const Button &b = g_buttons[i];
        if (tx >= b.x && tx < b.x + b.w && ty >= b.y && ty < b.y + b.h) {
          pending_btn = i;
          pending_id = b.id;
          pending_page = g_page;
          pending_rect = b;
          if (b.label && b.label[0])
            paint_button(b.x, b.y, b.w, b.h, b.label, rgb(96, 140, 205));
          else
            fill_rect(b.x, b.y, b.w, 3, kAccent);
          break;
        }
      }
    }
    if (touched && was_touched && dimmable && !touch_consumed) {
      int dx = tx - touch_x0, dy = ty - touch_y0;
      if (!swiping && !bright_blocked) {
        if (abs(dx) > 24 || abs(dy) > 24) {
          bright_blocked = true;  // moved too soon: a swipe/tap-slide, not brightness
          cancel_pending();
        } else if (millis() - touch_down_at >= 600) {
          swiping = true;  // long press held: brightness armed, anchor here
          touch_y0 = ty;
          bright0 = g_brightness;
          cancel_pending();
          g_hint_until = millis() + 1200;
          draw_bright_hint();
        }
      }
      if (swiping) {
        dy = ty - touch_y0;
        int pct = bright0 - dy * 90 / 160;  // full-height swipe ~90%
        if (pct < 10) pct = 10;
        if (pct > 100) pct = 100;
        if (pct != g_brightness) {
          g_brightness = pct;
          g_bright_dirty = true;
          apply_backlight();
        }
        g_hint_until = millis() + 1200;
        draw_bright_hint();
      }
    }
    if (!touched && was_touched) {
      if (touch_consumed) {
        touch_consumed = false;  // wake tap swallowed whole
      } else if (g_page == kStandby && pending_id < 0 && !swiping) {
        exit_standby();  // tap outside 立即休眠: back to the page before
      } else if (swiping) {
        if (g_bright_dirty) { g_bright_dirty = false; save_brightness(); }
      } else if (pending_id >= 0 && millis() >= g_tap_lock_until &&
                 pending_page == g_page &&
                 last_tx >= pending_rect.x && last_tx < pending_rect.x + pending_rect.w &&
                 last_ty >= pending_rect.y && last_ty < pending_rect.y + pending_rect.h) {
        // Release inside the same button on the same page: fire.
        // Sliding off, or the page changing under the finger, cancels.
        on_tap(pending_id);
      }
      pending_btn = -1; pending_id = -1; swiping = false; bright_blocked = false;
    }
    if (g_hint_until && millis() > g_hint_until) {
      g_hint_until = 0; g_hint_drawn = -1;
      // Erase only the hint rect and let partial repaint restore the
      // fields under it; a full-page repaint flashed the whole screen.
      fill_rect(100, 92, 120, 56, kBg);
      if (g_page == kStatus) {
        const char *labels[4] = {"手机 HID", "电脑 CLI", "Wi-Fi", "AirPlay"};
        for (int i = 0; i < 4; i++) draw_text(34, 88 + i * 30, labels[i], kFg);
      }
      if (g_page == kControl || g_page == kResult) g_full = true;
      g_drawn_valid = false;
      g_dirty = true;
    }
    backlight_ramp();
    was_touched = touched;
    // BOOT: short press wakes a black screen (consumed, even if held);
    // long press while awake = pairing fallback. Short press while
    // awake does nothing.
    if (digitalRead(kPinButton) == LOW) {
      if (!btn_down_at) {
        btn_down_at = millis();
        btn_fired = false;
        if (g_screen_off) {
          wake_screen();
          btn_consumed = true;
        }
      } else if (!btn_consumed && !btn_fired &&
                 millis() - btn_down_at > 1500 && g_page != kPairing) {
        btn_fired = true;
        g_dimmed = false;
        g_last_active = millis();
        open_pairing_flow(1);
        apply_backlight();
        g_dirty = true; g_full = true;
      }
    } else {
      btn_down_at = 0;
      btn_consumed = false;
      btn_fired = false;
    }

    if (g_page == kResult && g_result_until && millis() >= g_result_until) {
      g_result_until = 0;
      g_page = g_result_back; g_dirty = true; g_full = true;
    }
    if (g_page == kNet && millis() - g_net_entered > 180000) {
      ui_ble::close_provisioning();  // netcfg also caps at 180 s
      show_result("配网超时", "未连接家里 Wi-Fi", false, 3);
    }
    if (g_page == kNet) {
      // Provisioning landed while the user watches: close the loop.
      bool wifi;
      xSemaphoreTake(g_mutex, portMAX_DELAY);
      wifi = g_status.wifi_connected;
      xSemaphoreGive(g_mutex);
      if (wifi && !g_net_was_connected && millis() - g_net_entered > 2000)
        show_result("配网成功", "已连接家里 Wi-Fi", true, 0, 3000, kStatus);
    }
    if (g_page == kPairing) {
      // Core state machine outcome (snapshot): paired / timeout /
      // cancelled each land on the result page with a next step.
      int outcome, kind;
      xSemaphoreTake(g_mutex, portMAX_DELAY);
      outcome = g_status.pair_outcome;
      kind = g_status.pair_kind;
      xSemaphoreGive(g_mutex);
      if (outcome == 2)
        show_result("配对成功", kind == 2 ? "电脑已连接" : "当前目标手机", true, 0, 2500, kControl);
      else if (outcome == 3)  // timeout only ends the wait; the old pairing stays
        show_result("配对超时", "未配对新设备", false, kind ? kind : g_pair_kind, 0, kControl);
      else if (outcome == 4) {  // cancelled: straight back to control
        g_page = kControl;
        g_dirty = true;
        g_full = true;
      }
    }
    uint32_t now = millis();
    // Only repaint on change (pairing page: 1 s countdown tick). Repainting
    // the full screen every 500 ms made the panel visibly flicker, since a
    // glyph-by-glyph redraw takes a large fraction of that interval.
    bool tick = ((g_page == kPairing || g_page == kPairDetail || g_page == kNet ||
                  (g_page == kStandby && !g_screen_off)) && now - g_last_draw > 200);
    if (g_dirty || tick) {
      Status st;
      xSemaphoreTake(g_mutex, portMAX_DELAY);
      st = g_status;
      xSemaphoreGive(g_mutex);
      switch (g_page) {
        case kStatus: draw_status_page(st, g_full); break;
        case kControl: draw_control_page(st, g_full); break;
        case kResult: draw_result_page(g_full); break;
        case kPairing: draw_pairing_page(st, g_full); break;
        case kPairDetail: draw_pair_detail_page(st, g_full); break;
        case kSlots: draw_slots_page(st, g_full); break;
        case kConfirm: draw_confirm_page(g_full); break;
        case kNet: draw_net_page(st, g_full); break;
        case kStandby: draw_standby_page(g_full); break;
      }
      if (g_hint_until) { g_hint_drawn = -1; draw_bright_hint(); }
      g_last_draw = now;
      g_dirty = false;
      g_full = false;
    }
    vTaskDelay(pdMS_TO_TICKS(10));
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
  // Keep CS HIGH first: this panel must see SPI mode 2 primed (clock idle
  // high) while CS is high; selecting it before the first SPI transaction
  // leaves the screen blank/grey (vendor reset-before-CS sequence).
  if (!pca_write(0x03, 0xF8)) return false;
  if (!pca_write(0x01, 0x05)) return false;  // CS high, PA off, camera off
  pinMode(kPinDc, OUTPUT);
  ledcAttach(kPinBl, 20000, 10);  // inverted PWM backlight (see above)
  backlight_pct(0);             // off during init (active-low)
  pinMode(kPinButton, INPUT_PULLUP);
  spi.begin(kPinSck, -1, kPinMosi, -1);
  // Prime SPI mode 2 with a dummy byte while CS stays high.
  spi.beginTransaction(SPISettings(40000000, MSBFIRST, SPI_MODE2));
  spi.transfer(0x00);
  spi.endTransaction();
  delay(10);
  if (!pca_write(0x01, 0x04)) return false;  // now select LCD (CS low)
  delay(10);
  lcd_cmd(0x01); delay(150);          // SWRESET
  lcd_cmd(0x11); delay(150);          // SLPOUT
  lcd_cmd(0x3A); lcd_data1(0x55);     // COLMOD 16bpp
  lcd_cmd(0x36); lcd_data1(0x60);     // MADCTL landscape (MV|MX), verify on HW
  // Standard ST7789 240x320 panel params (porch/gate/vcom/gamma); without
  // these some panels stay washed-out grey even with DISPON.
  lcd_cmd(0xB2); { const uint8_t d[] = {0x0C, 0x0C, 0x00, 0x33, 0x33}; lcd_data(d, 5); }  // PORCTRL
  lcd_cmd(0xB7); lcd_data1(0x35);     // GCTRL
  lcd_cmd(0xBB); lcd_data1(0x19);     // VCOMS
  lcd_cmd(0xC0); lcd_data1(0x2C);     // LCMCTRL
  lcd_cmd(0xC2); lcd_data1(0x01);     // VDVVRHEN
  lcd_cmd(0xC3); lcd_data1(0x12);     // VRHS
  lcd_cmd(0xC4); lcd_data1(0x20);     // VDVS
  lcd_cmd(0xC6); lcd_data1(0x0F);     // FRCTRL2
  lcd_cmd(0xD0); { const uint8_t d[] = {0xA4, 0xA1}; lcd_data(d, 2); }  // PWCTRL1
  lcd_cmd(0xE0); { const uint8_t d[] = {0xD0,0x04,0x0D,0x11,0x13,0x2B,0x3F,0x54,0x4C,0x18,0x0D,0x0B,0x1F,0x23}; lcd_data(d, 14); }  // PVGAMCTRL
  lcd_cmd(0xE1); { const uint8_t d[] = {0xD0,0x04,0x0C,0x11,0x13,0x2C,0x3F,0x44,0x51,0x2F,0x1F,0x1F,0x20,0x23}; lcd_data(d, 14); }  // NVGAMCTRL
  lcd_cmd(0x21);                      // INVON (IPS panel)
  lcd_cmd(0x13);                      // NORON
  lcd_cmd(0x29); delay(50);           // DISPON
  fill_rect(0, 0, kW, kH, kBg);
  {  // restore saved brightness (10..100, default 100)
    Preferences pr;
    if (pr.begin("boardui", true)) {
      g_brightness = pr.getUChar("bright", 100);
      pr.end();
    }
    if (g_brightness < 10) g_brightness = 10;
    if (g_brightness > 100) g_brightness = 100;
  }
  apply_backlight();                  // backlight on at saved brightness
  g_bl_current = g_bl_target;
  backlight_pct(g_bl_current);
  g_last_active = millis();
  imu_begin();  // QMI8658 for auto-rotation; absence just disables flipping
  xTaskCreatePinnedToCore(ui_task, "board_ui", 6144, nullptr, 2, nullptr, 0);
  return true;
}

void set_status(const Status &s) {
  if (!g_mutex) return;
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  bool changed = s.hid_connected != g_status.hid_connected ||
                 s.cli_connected != g_status.cli_connected ||
                 strcmp(s.cli_via, g_status.cli_via) != 0 ||
                 s.cli_paired_count != g_status.cli_paired_count ||
                 strcmp(s.cli_paired_label, g_status.cli_paired_label) != 0 ||
                 s.wifi_connected != g_status.wifi_connected ||
                 strcmp(s.wifi_mode, g_status.wifi_mode) != 0 ||
                 strcmp(s.ap_ssid, g_status.ap_ssid) != 0 ||
                 strcmp(s.ip, g_status.ip) != 0 ||
                 s.airplay != g_status.airplay ||
                 strcmp(s.ble_name, g_status.ble_name) != 0 ||
                 strcmp(s.fw_version, g_status.fw_version) != 0 ||
                 s.pair_outcome != g_status.pair_outcome ||
                 s.pair_kind != g_status.pair_kind;
  // pair_left_s deliberately excluded: the pairing page ticks at
  // 200 ms and repaints only the countdown rect when the second flips.
  if (s.slot_count != g_status.slot_count) changed = true;
  for (int i = 0; i < Status::kMaxSlots && !changed; i++)
    changed = s.slots[i].bonded != g_status.slots[i].bonded ||
              s.slots[i].connected != g_status.slots[i].connected ||
              s.slots[i].current != g_status.slots[i].current ||
              strcmp(s.slots[i].name, g_status.slots[i].name) != 0;
  g_status = s;
  xSemaphoreGive(g_mutex);
  // State changes do not reset the idle timer and never wake a black
  // screen (disconnect while dark stays dark until touch/BOOT).
  if (changed && g_page != kStandby && !g_screen_off) g_dirty = true;
}

void open_pairing_page() {
  g_screen_off = false;
  g_dimmed = false;
  g_last_active = millis();
  apply_backlight();
  open_pairing_flow(1);
  g_dirty = true; g_full = true;
}

}  // namespace board_ui
