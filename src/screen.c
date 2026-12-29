/*
 * The MIT License (MIT)
 *
 * Copyright (c) 2020 Ha Thach (tinyusb.org) for Adafruit Industries
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#include "boards.h"

#include <string.h>

#ifdef HAS_DISPLAY

#ifndef BANNER_TEXT
#if defined(GFSK_DFU) && (GFSK_DFU == 1)
#define BANNER_TEXT "made by kasvoton . meshcore.pt"
#else
#define BANNER_TEXT "made by oltaco / github.com/oltaco"
#endif
#endif //BANNER_TEXT

// Radio profile label, white on the black strip under the bottom bar (GFSK builds only). Default matches gdfu_config.h (433).
#if defined(GFSK_DFU_REPEATER) && (GFSK_DFU_REPEATER == 1)
#if defined(GDFU_PROFILE) && (GDFU_PROFILE == 2)
#define PROFILE_TEXT "864.1 MHz"
#elif defined(GDFU_PROFILE) && (GDFU_PROFILE == 3)
#define PROFILE_TEXT "915 MHz"
#else
#define PROFILE_TEXT "433 MHz"
#endif
// Black strip below bar3 (panel rows not covered by the bars); profile centered in it, white.
#define GFSK_STRIP_Y (SCREEN_BAR3_Y + SCREEN_BAR3_H)
#define GFSK_STRIP_H (DISPLAY_HEIGHT - GFSK_STRIP_Y)
#ifndef PROFILE_TEXT_Y
#define PROFILE_TEXT_Y (GFSK_STRIP_Y + (GFSK_STRIP_H - 8) / 2)
#endif
#endif

#include <stdlib.h>

// Size independent kerning
#define CHAR_ADV(n)  (5 * (n) + 1)   // cursor step between chars
#define CHAR_INK(n)  (6 * (n))       // columns printch actually writes
#define TEXT_WIDTH(n, len)  ((len) ? CHAR_ADV(n) * ((len) - 1) + CHAR_INK(n) : 0)

#define COL0(r, g, b) ((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3))
#define COL(c) COL0((c >> 16) & 0xff, (c >> 8) & 0xff, c & 0xff)

enum {
  COLOR_BLACK = 0,
  COLOR_WHITE = 1,
  COLOR_RED = 2,
  COLOR_PINK = 3,
  COLOR_ORANGE = 4,
  COLOR_YELLOW = 5,
  COLOR_CYAN = 6,
  COLOR_GREEN = 7,
  COLOR_BLUE = 8,
  COLOR_AQUA = 9,
  COLOR_PURPLE = 10,
};

// 16-bit 565 color from 24-bit 888 format
const uint16_t palette[] = {
    COL(0x000000), // 0
    COL(0xffffff), // 1
    COL(0xff2121), // 2
    COL(0xff93c4), // 3
    COL(0xff8135), // 4
    COL(0xfff609), // 5
    COL(0x249ca3), // 6
    COL(0x78dc52), // 7
    COL(0x003fad), // 8
    COL(0x87f2ff), // 9
    COL(0x8e2ec4), // 10

    COL(0xa4839f), // 11
    COL(0x5c406c), // 12
    COL(0xe5cdc4), // 13
    COL(0x91463d), // 14
    COL(0x000000), // 15
};

// inital display-size agnostic hack
#ifndef SCREEN_BAR1_Y
#define SCREEN_BAR1_Y       0
#endif
#ifndef SCREEN_BAR1_H
#define SCREEN_BAR1_H       52
#endif

#ifndef SCREEN_BAR2_Y
#define SCREEN_BAR2_Y       52
#endif
#ifndef SCREEN_BAR2_H
#define SCREEN_BAR2_H       55
#endif

#ifndef SCREEN_BAR3_Y
#define SCREEN_BAR3_Y       107
#endif
#ifndef SCREEN_BAR3_H
#define SCREEN_BAR3_H       14
#endif
#ifndef fileLogo_X
#define fileLogo_X           0
#endif
#ifndef arrowLogo_X
#define arrowLogo_X          65
#endif
#ifndef pendriveLogo_X
#define pendriveLogo_X       129
#endif
#ifndef DISPLAY_TITLE_Y
#define DISPLAY_TITLE_Y      5
#endif
#ifndef UF2_VERSION_BASE_Y
#define UF2_VERSION_BASE_Y   40
#endif
#ifndef BANNER_TEXT_X
#define BANNER_TEXT_X        23
#endif
#ifndef BANNER_TEXT_Y
#define BANNER_TEXT_Y        110
#endif
#ifndef BLE_OTA_Y
#define BLE_OTA_Y            65
#endif
#ifdef DISPLAY_PIN_SDA
#define VERSION_COLOR        COLOR_WHITE // monochrome: only white lights up
#else
#define VERSION_COLOR        COLOR_PURPLE
#endif
#ifndef FONT_SIZE_LARGE
#define FONT_SIZE_LARGE      4
#endif


// TODO only buffer partial screen to save SRAM
// ESP32s2 can only statically allocated DRAM up to 160KB.
// the remaining 160KB can only be allocated at runtime as heap.
static uint8_t frame_buf[DISPLAY_WIDTH * DISPLAY_HEIGHT];
//static uint8_t* frame_buf;

extern const uint8_t font8[];
extern const uint8_t fileLogo[];
extern const uint8_t pendriveLogo[];
extern const uint8_t arrowLogo[];

//--------------------------------------------------------------------+
//
//--------------------------------------------------------------------+

// print character
static void printch(int x, int y, int color, const uint8_t* fnt, int size) {
  for (int i = 0; i < 6 * size; ++i) {
    uint8_t* p = frame_buf + (x + i) * DISPLAY_HEIGHT + y;
    uint8_t b = fnt[i / size];
    for (int j = 0; j < 8; ++j) {
      if (b & (1u << j)) {
        for (int k = 0; k < size; ++k) p[k] = color;
      }
      p += size;
    }
  }
}

#ifndef DISPLAY_PIN_SDA // the OLED shows no icons
// print icon
static void printicon(int x, int y, int color, const uint8_t* icon) {
  int w = *icon++;
  int h = *icon++;
  int sz = *icon++;

  uint8_t mask = 0x80;
  int runlen = 0;
  int runbit = 0;
  uint8_t lastb = 0x00;

  for (int i = 0; i < w; ++i) {
    uint8_t* p = frame_buf + (x + i) * DISPLAY_HEIGHT + y;
    for (int j = 0; j < h; ++j) {
      int c = 0;
      if (mask != 0x80) {
        if (lastb & mask) {
          c = 1;
        }
        mask <<= 1;
      } else if (runlen) {
        if (runbit) {
          c = 1;
        }
        runlen--;
      } else {
        if (sz-- <= 0) {
          //TU_LOG1("Screen Panic code = 10");
        }
        lastb = *icon++;
        if (lastb & 0x80) {
          runlen = lastb & 63;
          runbit = lastb & 0x40;
        } else {
          mask = 0x01;
        }
        --j;
        continue; // restart
      }
      if (c) {
        *p = color;
      }
      p++;
    }
  }
}
#endif

static void print(int x, int y, int color, const char* text, int size) {
  // A line that is too wide gets narrower spaces (the 22-character banner on a 128 px OLED).
  int const space = x + TEXT_WIDTH(size, (int) strlen(text)) > DISPLAY_WIDTH ? 4 * size : CHAR_ADV(size);
  while (*text) {
    char c = *text++;
    c -= ' ';
    printch(x, y, color, &font8[c * 6], size);
    x += c ? CHAR_ADV(size) : space;
    if (x + CHAR_INK(size) > DISPLAY_WIDTH) {
      // Next char won't fit.
      return;
    }
  }
}

static inline void print_centered(int y, int color, const char* text, int size) {
  int len = (int) strlen(text);
  int text_x = (DISPLAY_WIDTH - TEXT_WIDTH(size, len)) / 2;
  print(text_x >= 0 ? text_x : 0, y, color, text, size);
}

//--------------------------------------------------------------------+
//
//--------------------------------------------------------------------+

#ifdef DISPLAY_PIN_SDA
// Monochrome OLED: only COLOR_WHITE lights a pixel; bars in other colours stay dark.
// Packs the column-major buffer into the SH1106's 8-pixel pages.
static void draw_screen(uint8_t const* fb) {
  for (int page = 0; page < DISPLAY_HEIGHT / 8; ++page) {
    uint8_t row[DISPLAY_WIDTH];
    for (int x = 0; x < DISPLAY_WIDTH; ++x) {
      uint8_t const* col = fb + x * DISPLAY_HEIGHT + page * 8;
      uint8_t bits = 0;
      for (int j = 0; j < 8; ++j) bits |= (uint8_t) ((col[j] == COLOR_WHITE) << j);
      row[x] = bits;
    }
    board_display_draw_line(page, row, sizeof(row));
  }
}
#else
static void draw_screen(uint8_t const* fb) {
  uint8_t const* p = fb;
  for (int y = 0; y < DISPLAY_WIDTH; ++y) {
    uint8_t cc[DISPLAY_HEIGHT * 2];
    uint32_t dst = 0;
    for (int x = 0; x < DISPLAY_HEIGHT; ++x) {
      uint16_t color = palette[*p++ & 0xf];
      cc[dst++] = color >> 8;
      cc[dst++] = color & 0xff;
    }

    board_display_draw_line(y, cc, sizeof(cc));
  }
}
#endif

// draw color bar
static void drawBar(int y, int h, int color) {
  // Clip: the default bar layout targets 135-row TFTs.
  if (y >= DISPLAY_HEIGHT) return;
  if (y + h > DISPLAY_HEIGHT) h = DISPLAY_HEIGHT - y;
  for (int x = 0; x < DISPLAY_WIDTH; ++x) {
    memset(frame_buf + x * DISPLAY_HEIGHT + y, color, h);
  }
}

// draw drag & drop screen
void screen_draw_drag(void) {
  drawBar(SCREEN_BAR1_Y, SCREEN_BAR1_H, COLOR_GREEN);
  drawBar(SCREEN_BAR2_Y, SCREEN_BAR2_H, COLOR_BLUE);
  drawBar(SCREEN_BAR3_Y, SCREEN_BAR3_H, COLOR_ORANGE);

  // Print title, version, banner.
  print_centered(DISPLAY_TITLE_Y, COLOR_WHITE, DISPLAY_TITLE, FONT_SIZE_LARGE);
  print_centered(UF2_VERSION_BASE_Y, VERSION_COLOR, UF2_VERSION_BASE, 1);
  print_centered(BANNER_TEXT_Y, COLOR_WHITE, BANNER_TEXT, 1);

#ifdef DISPLAY_PIN_SDA
  print_centered(BLE_OTA_Y, COLOR_WHITE, "USB DFU", FONT_SIZE_LARGE);
#else
#ifndef DRAG
#define DRAG 70
#endif
#ifndef DRAGX
#define DRAGX 47
#endif
  printicon(DRAGX + fileLogo_X, DRAG + 5, COLOR_WHITE, fileLogo);
  printicon(DRAGX + arrowLogo_X, DRAG, COLOR_WHITE, arrowLogo);
  printicon(DRAGX + pendriveLogo_X, DRAG, COLOR_WHITE, pendriveLogo);
  #ifndef NOLABELS
  print(22, DRAG - 12, COLOR_WHITE, "firmware.uf2", 1);
  print(160, DRAG - 12, COLOR_WHITE, UF2_VOLUME_LABEL, 1);
  #endif // NOLABELS
#endif

  draw_screen(frame_buf);
}

void screen_draw_ble(void) {
  drawBar(SCREEN_BAR1_Y, SCREEN_BAR1_H, COLOR_GREEN);
  drawBar(SCREEN_BAR2_Y, SCREEN_BAR2_H, COLOR_BLUE);
  drawBar(SCREEN_BAR3_Y, SCREEN_BAR3_H, COLOR_ORANGE);

  // Print title, version, OTA, banner
  print_centered(DISPLAY_TITLE_Y, COLOR_WHITE, DISPLAY_TITLE, FONT_SIZE_LARGE);
  print_centered(UF2_VERSION_BASE_Y, VERSION_COLOR, UF2_VERSION_BASE, 1);
#if defined(GFSK_DFU_REPEATER) && (GFSK_DFU_REPEATER == 1)
  print_centered(BLE_OTA_Y, COLOR_WHITE, "GFSK DFU", FONT_SIZE_LARGE);
#else
  print_centered(BLE_OTA_Y, COLOR_WHITE, "BLE OTA", FONT_SIZE_LARGE);
#endif
  print_centered(BANNER_TEXT_Y, COLOR_WHITE, BANNER_TEXT, 1);
#if defined(PROFILE_TEXT)
  drawBar(GFSK_STRIP_Y, GFSK_STRIP_H, COLOR_BLACK);
  print_centered(PROFILE_TEXT_Y, COLOR_WHITE, PROFILE_TEXT, 1);
#endif

  draw_screen(frame_buf);
}

#if defined(GFSK_DFU_COMPANION) && (GFSK_DFU_COMPANION == 1)
#include "ble_proxy.h"
#include "gdfu_proxy.h"
#include "screen_proxy_logic.h"

// Live proxy page, the ESP32 proxy OLED layout (1x on a 128x64 OLED, 2x on a 240x135 TFT):
//   title band | STATE*TARGET | (spacer) | freq bw | QUEUE:n/8 ERR:n | progress bar
// No snprintf: it costs ~5 KB of newlib the image does not have.
// A full redraw is 240x135x2 bytes over SPIM0 at 4 MHz, about 130 ms of
// blocking. The radio sits on SPIM2 and holds a received frame in its FIFO
// (DIO1 is a level), and the SoftDevice runs BLE from interrupts, so the
// 2 s streaming throttle keeps this off the RF deadlines (2 s DATA ACK).
// The OLED redraw is 8 pages over I2C at 400 kHz, about 25 ms.
#ifdef DISPLAY_PIN_SDA
#define PROXY_SCALE     1
#define PROXY_TEXT_X    0
#define PROXY_BAND_Y    2
#define PROXY_BAND_H    12
#define PROXY_TITLE_Y   4
#define PROXY_STATE_Y   16
#define PROXY_FREQ_Y    32
#define PROXY_QUEUE_Y   40
#define PROXY_BAR_X     0
#define PROXY_BAR_Y     56
#define PROXY_BAR_H     8
#define PROXY_BAND_COLOR COLOR_WHITE
#define PROXY_BODY_COLOR COLOR_BLACK
#define PROXY_FILL_COLOR COLOR_WHITE
#else
#define PROXY_SCALE     2
#define PROXY_TEXT_X    6
#define PROXY_BAND_Y    0
#define PROXY_BAND_H    30
#define PROXY_TITLE_Y   7
#define PROXY_STATE_Y   35
#define PROXY_FREQ_Y    67
#define PROXY_QUEUE_Y   87
#define PROXY_BAR_X     6
#define PROXY_BAR_Y     114
#define PROXY_BAR_H     16
#define PROXY_BAND_COLOR COLOR_GREEN
#define PROXY_BODY_COLOR COLOR_BLUE
#define PROXY_FILL_COLOR COLOR_ORANGE
#endif
#define PROXY_BAR_W     (DISPLAY_WIDTH - 2 * PROXY_BAR_X)

static char* put_str(char* p, const char* s) {
  while (*s) *p++ = *s++;
  return p;
}

static char* put_uint(char* p, uint32_t v, int min_digits) {
  char tmp[10];
  int n = 0;
  do { tmp[n++] = (char) ('0' + v % 10u); v /= 10u; } while (v);
  while (n < min_digits) tmp[n++] = '0';
  while (n) *p++ = tmp[--n];
  return p;
}

static char* put_hex32(char* p, uint32_t v) {
  for (int i = 28; i >= 0; i -= 4) *p++ = "0123456789ABCDEF"[(v >> i) & 0xF];
  return p;
}

static void draw_proxy_page(const gdfu_proxy_status_t* st) {
  char line[40];
  char* p;
  drawBar(0, DISPLAY_HEIGHT, PROXY_BODY_COLOR);
  drawBar(PROXY_BAND_Y, PROXY_BAND_H, PROXY_BAND_COLOR);
  print_centered(PROXY_TITLE_Y, COLOR_BLACK, ble_proxy_name(), PROXY_SCALE);

  p = line;
  if (st->last_error) {
    p = put_str(p, "ERR ");
    p = put_uint(p, st->last_error, 1);
  } else {
    p = put_str(p, st->flashing ? "FLASHING" : st->target_id ? "READY" : "IDLE");
  }
  p = put_str(p, " * ");
  p = st->target_id ? put_hex32(p, st->target_id) : put_str(p, "NONE");
  *p = 0;
  print(PROXY_TEXT_X, PROXY_STATE_Y, COLOR_WHITE, line, PROXY_SCALE);

  p = put_uint(line, st->frequency_hz / 1000000u, 1);
  *p++ = '.';
  p = put_uint(p, (st->frequency_hz / 1000u) % 1000u, 3);
  p = put_str(p, "MHZ ");
  p = put_uint(p, st->rx_bandwidth_hz / 1000u, 1);
  p = put_str(p, "KHZ");
  *p = 0;
  print(PROXY_TEXT_X, PROXY_FREQ_Y, COLOR_WHITE, line, PROXY_SCALE);

  p = put_str(line, "QUEUE:");
  p = put_uint(p, st->queue_count, 1);
  *p++ = '/';
  p = put_uint(p, GDFU_PROXY_QUEUE_CHUNKS, 1);
  p = put_str(p, " ERR:");
  p = put_uint(p, st->error_count, 1);
  *p = 0;
  print(PROXY_TEXT_X, PROXY_QUEUE_Y, COLOR_WHITE, line, PROXY_SCALE);

  // Progress bar: white outline, PROXY_FILL_COLOR fill.
  uint32_t const fill = screen_proxy_progress_px(st->confirmed_bytes, st->total_bytes, PROXY_BAR_W);
  for (int x = PROXY_BAR_X; x < PROXY_BAR_X + PROXY_BAR_W; ++x) {
    uint8_t* col = frame_buf + x * DISPLAY_HEIGHT + PROXY_BAR_Y;
    int const inside = x - PROXY_BAR_X;
    memset(col, (uint32_t) inside < fill ? PROXY_FILL_COLOR : COLOR_BLACK, PROXY_BAR_H);
    col[0] = COLOR_WHITE;
    col[PROXY_BAR_H - 1] = COLOR_WHITE;
    if (inside == 0 || inside == PROXY_BAR_W - 1) memset(col, COLOR_WHITE, PROXY_BAR_H);
  }
  draw_screen(frame_buf);
}

// Boot splash, as on the ESP32 proxy. Shown for 5 s without blocking the loop,
// so BLE is already advertising behind it.
#define PROXY_SPLASH_MS 5000
static void draw_proxy_splash(void) {
  memset(frame_buf, COLOR_BLACK, sizeof(frame_buf));
#ifdef DISPLAY_PIN_SDA
  print_centered(12, COLOR_WHITE, "GFSK DFU PROXY", 1);
  print_centered(28, COLOR_WHITE, UF2_VERSION_BASE, 1);
  print_centered(40, COLOR_WHITE, "by kasvoton", 1);
  print_centered(50, COLOR_WHITE, "meshcore.pt", 1);
#else
  print_centered(20, COLOR_WHITE, "GFSK DFU PROXY", 3);
  print_centered(56, COLOR_WHITE, UF2_VERSION_BASE, 2);
  print_centered(84, COLOR_WHITE, "by kasvoton", 2);
  print_centered(104, COLOR_WHITE, "meshcore.pt", 2);
#endif
  draw_screen(frame_buf);
}

void screen_proxy_tick(uint32_t now_ms) {
  static gdfu_proxy_status_t shown;
  static bool first = true;
  static bool splash = true;
  static uint32_t last_ms;
  if (splash) {
    if (first) {
      draw_proxy_splash();
      last_ms = now_ms;
      first = false;
    }
    if ((uint32_t) (now_ms - last_ms) < PROXY_SPLASH_MS) return;
    splash = false;
    first = true;
  }
  gdfu_proxy_status_t st;
  memset(&st, 0, sizeof(st)); // padding takes part in memcmp
  gdfu_proxy_status(&st);
  // The redraw (~130 ms SPI, ~25 ms I2C) blocks the loop: never start it while a frame is on
  // air or its ACK is due, or the ACK is missed and the chunk waits 2 s.
  if (st.rf_busy) return;
  st.rf_busy = false;
  bool const dirty = first || memcmp(&st, &shown, sizeof(st)) != 0;
  bool const streaming = st.flashing;
  if (!screen_proxy_should_redraw(dirty, streaming && !first, last_ms, now_ms)) return;
  first = false;
  last_ms = now_ms;
  shown = st;
  draw_proxy_page(&st);
}
#endif

#endif
