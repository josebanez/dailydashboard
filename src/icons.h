// Procedural weather icons.
//
// Flat vector shapes drawn with TFT_eSPI primitives (Seeed_GFX's EPaper
// class is a TFT_eSPI subclass) -- no image assets. The accent color for
// the sun disc, rain streaks, and lightning bolt is board::SHADE_DARK (dark
// gray; see board.h). Must be called while the display is in gray mode
// (epaper.initGrayMode(board::GRAY_LEVELS)).
#pragma once

#include <TFT_eSPI.h>

namespace icons {

// Draws a `size`x`size` icon with its top-left corner at (x, y).
// `category` matches weather::describe()'s second output: "clear",
// "partly-cloudy", "cloudy", "fog", "drizzle", "rain", "freezing-rain",
// "snow", "thunderstorm", or anything else (falls back to "cloudy").
void draw(TFT_eSPI &gfx, int x, int y, int size, const char *category,
          bool isDay);

} // namespace icons
