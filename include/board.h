// Everything that differs between the supported reTerminal models, in
// one place. Which model is built is picked by platformio.ini's env
// (`pio run -e reterminal_e1001` or `-e reterminal_e1003`), which sets
// BOARD_SCREEN_COMBO -- Seeed_GFX's own panel selector (see
// src/driver.h) -- so the panel driver and this file can't disagree.
//
//   E1001: 7.5"  800x480,   4 gray levels (UC8179)
//   E1003: 10.3" 1872x1404, 16 gray levels (ED103TC2 / IT8951)
//
// Pins that are the same on both (KEY0-2 on GPIO 3/4/5, buzzer 45,
// SHT40/RTC I2C on 19/20, battery ADC on 1) stay in main.cpp.
#pragma once

#include "driver.h"

#if BOARD_SCREEN_COMBO == 522
#define BOARD_E1003 1
#elif BOARD_SCREEN_COMBO == 520
#define BOARD_E1001 1
#else
#error "Unsupported BOARD_SCREEN_COMBO -- expected 520 (E1001) or 522 (E1003)"
#endif

namespace board {

#if defined(BOARD_E1003)

constexpr const char *NAME = "reTerminal E1003";
constexpr int PANEL_WIDTH = 1872;
constexpr int PANEL_HEIGHT = 1404;
constexpr int GRAY_LEVELS = 16; // pass to epaper.initGrayMode()

// The layout was designed on the E1001's 800x480; here every pixel
// measurement is multiplied by 7/3 (800 -> 1866, just under 1872), and
// the fonts are the E1001's sizes x 7/3 rounded down (fonts.h), so
// text can't outgrow the column budgets it was measured against. The
// panel is proportionally taller (4:3 vs 5:3); layout code anchors to
// HEIGHT, so the extra ~280px goes to more schedule rows and roomier
// outlook rows rather than empty space.
constexpr int SCALE_NUM = 7;
constexpr int SCALE_DEN = 3;

// Differ from the E1001: GPIO21 here powers the IT8951 display
// controller (Seeed_GFX's ITE_ENABLE), so the battery divider's enable
// moved to GPIO40, and the user LED moved from GPIO6 to GPIO16. From the
// E1003 schematic pin table (github.com/ar0v3r/reTerminal-E1003-ESPHome)
// and Seeed's E10xx peripherals cookbook.
constexpr int LED_PIN = 16;
constexpr int BATTERY_ENABLE_PIN = 40;

// Display power enables (Seeed_GFX's TFT_ENABLE and ITE_ENABLE). The
// library drives them HIGH in epaper.begin() and leaves them there, so
// main.cpp switches them off for deep sleep.
constexpr int PANEL_ENABLE_PIN = 11;
constexpr int ITE_ENABLE_PIN = 21;

#else // E1001

constexpr const char *NAME = "reTerminal E1001";
constexpr int PANEL_WIDTH = 800;
constexpr int PANEL_HEIGHT = 480;
constexpr int GRAY_LEVELS = 4;
constexpr int SCALE_NUM = 1;
constexpr int SCALE_DEN = 1;
constexpr int LED_PIN = 6;
constexpr int BATTERY_ENABLE_PIN = 21;

#endif

// Scales an E1001-layout pixel measurement to this panel.
constexpr int px(int v) { return v * SCALE_NUM / SCALE_DEN; }

// The four shades the dashboard uses, as this panel's gray-mode color
// indices (0 = black .. GRAY_LEVELS-1 = white). On the E1001 these are
// TFT_GRAY_0..3; on the E1003's 16 levels, the same four evenly spaced
// steps (0/5/10/15) so it looks the same.
constexpr uint16_t SHADE_BLACK = 0;
constexpr uint16_t SHADE_DARK = (GRAY_LEVELS - 1) / 3;      // 1 or 5
constexpr uint16_t SHADE_LIGHT = 2 * (GRAY_LEVELS - 1) / 3; // 2 or 10
constexpr uint16_t SHADE_WHITE = GRAY_LEVELS - 1;           // 3 or 15

} // namespace board
