#include "icons.h"

#include "board.h"

#include <cmath>
#include <cstring>

namespace icons {
namespace {

// See the note in icons.h.
constexpr uint16_t ICON_BLACK = board::SHADE_BLACK;
constexpr uint16_t ICON_ACCENT = board::SHADE_DARK;
constexpr uint16_t ICON_WHITE = board::SHADE_WHITE;
constexpr uint16_t CLOUD_FILL = board::SHADE_LIGHT;
constexpr uint16_t STORM_CLOUD_FILL = board::SHADE_DARK; // rain, thunderstorm

// TFT_eSPI has no filled-ellipse-with-outline primitive, so fill then stroke the
// boundary `lw` times at shrinking radius to fake a stroke width.
void filledEllipseOutline(TFT_eSPI &g, int cx, int cy, int rx, int ry,
                           uint16_t fill, uint16_t outline, int lw) {
  g.fillEllipse(cx, cy, rx, ry, fill);
  for (int i = 0; i < lw; i++) {
    g.drawEllipse(cx, cy, max(1, rx - i), max(1, ry - i), outline);
  }
}

void sun(TFT_eSPI &g, int originX, int originY, int size, bool small) {
  float cx = originX + size * (small ? 0.32f : 0.5f);
  float cy = originY + size * (small ? 0.3f : 0.42f);
  float r = size * (small ? 0.14f : 0.22f);
  int lw = max(1, size / 30);
  filledEllipseOutline(g, cx, cy, r, r, ICON_ACCENT, ICON_BLACK, lw);

  float rayLen = r * 0.7f;
  for (int i = 0; i < 8; i++) {
    float angle = 2 * PI * i / 8;
    float x1 = cx + cosf(angle) * (r + size * 0.03f);
    float y1 = cy + sinf(angle) * (r + size * 0.03f);
    float x2 = cx + cosf(angle) * (r + rayLen);
    float y2 = cy + sinf(angle) * (r + rayLen);
    // Thickened along y like the other strokes here: 1px at the E1001's
    // 60px icon, scaling up with the E1003's larger ones.
    for (int w = 0; w < max(1, size / 60); w++)
      g.drawLine(x1, y1 + w, x2, y2 + w, ICON_BLACK);
  }
}

void moon(TFT_eSPI &g, int originX, int originY, int size, bool small) {
  float cx = originX + size * (small ? 0.32f : 0.5f);
  float cy = originY + size * (small ? 0.28f : 0.4f);
  float r = size * (small ? 0.14f : 0.22f);
  g.fillEllipse(cx, cy, r, r, ICON_BLACK);
  float offset = r * 0.55f;
  g.fillEllipse(cx + offset, cy - offset * 0.3f, r, r, ICON_WHITE);
}

void cloud(TFT_eSPI &g, int originX, int originY, int size, float top,
           bool big, uint16_t fill) {
  float width = size * (big ? 0.86f : 0.72f);
  float left = originX + (size - width) / 2;
  top += originY;
  float bodyH = size * (big ? 0.34f : 0.28f);
  int baseY = top + bodyH;
  int lw = max(2, size / 25);

  float bx[] = {0.28f, 0.5f, 0.72f};
  float bs[] = {0.55f, 0.7f, 0.55f};
  float cy = top + bodyH * 0.5f;
  // Outline pass, then fill pass, so the overlapping circles read as one
  // silhouette instead of showing each other's outlines inside the cloud.
  for (int i = 0; i < 3; i++) {
    g.fillCircle(left + width * bx[i], cy, bodyH * bs[i], ICON_BLACK);
  }
  for (int i = 0; i < 3; i++) {
    g.fillCircle(left + width * bx[i], cy, max(1.0f, bodyH * bs[i] - lw),
                 fill);
  }

  // Flatten the bottom: erase the circles below the base line, then stroke
  // the base line between the outer circles' edges.
  float leftR = bodyH * bs[0], rightR = bodyH * bs[2];
  float leftX = left + width * bx[0], rightX = left + width * bx[2];
  int eraseX = leftX - leftR - 1;
  g.fillRect(eraseX, baseY, rightX + rightR + 2 - eraseX,
             cy + bodyH * bs[1] - baseY + 2, ICON_WHITE);
  float dy = baseY - cy;
  float leftHalf = sqrtf(max(0.0f, leftR * leftR - dy * dy));
  float rightHalf = sqrtf(max(0.0f, rightR * rightR - dy * dy));
  for (int w = 1; w <= lw; w++) {
    g.drawLine(leftX - leftHalf, baseY - w, rightX + rightHalf, baseY - w,
               ICON_BLACK);
  }
}

void fogLines(TFT_eSPI &g, int originX, int originY, int size) {
  int lw = max(2, size / 30);
  for (int i = 0; i < 3; i++) {
    float y = originY + size * 0.72f + i * size * 0.09f;
    float inset = size * (i % 2 == 0 ? 0.12f : 0.22f);
    for (int w = 0; w < lw; w++) {
      g.drawLine(originX + inset, y + w, originX + size - inset, y + w,
                 ICON_BLACK);
    }
  }
}

void rain(TFT_eSPI &g, int originX, int originY, int size, int count) {
  float y0 = originY + size * 0.78f;
  int lw = max(2, size / 22);
  float xs3[] = {0.32f, 0.5f, 0.68f};
  float xs2[] = {0.38f, 0.62f};
  float *xs = count == 3 ? xs3 : xs2;
  for (int i = 0; i < count; i++) {
    float x = originX + size * xs[i];
    for (int w = 0; w < lw; w++) {
      g.drawLine(x + w, y0, x - size * 0.06f + w, y0 + size * 0.16f,
                 ICON_ACCENT);
    }
  }
}

void snowflakeAt(TFT_eSPI &g, float cx, float cy, float r) {
  int lw = max(1, (int)(r / 2.5f));
  for (int i = 0; i < 3; i++) {
    float angle = PI / 3 * i;
    float x1 = cx - cosf(angle) * r, y1 = cy - sinf(angle) * r;
    float x2 = cx + cosf(angle) * r, y2 = cy + sinf(angle) * r;
    for (int w = 0; w < lw; w++) {
      g.drawLine(x1, y1 + w, x2, y2 + w, ICON_BLACK);
    }
  }
}

void snow(TFT_eSPI &g, int originX, int originY, int size) {
  float fs[] = {0.32f, 0.5f, 0.68f};
  for (float f : fs) {
    snowflakeAt(g, originX + size * f, originY + size * 0.82f, size * 0.06f);
  }
}

// TFT_eSPI has no general filled-polygon call, only fillTriangle. Fan
// triangulation from the first vertex is exact for a convex outline and a
// close-enough approximation for this near-convex bolt zigzag.
void bolt(TFT_eSPI &g, int originX, int originY, int size) {
  float cx = originX + size * 0.5f;
  float top = originY + size * 0.68f;
  float px[] = {cx + size * 0.06f,  cx - size * 0.10f, cx + size * 0.02f,
                cx - size * 0.08f,  cx + size * 0.14f, cx + size * 0.02f};
  float py[] = {top,               top + size * 0.18f, top + size * 0.18f,
                top + size * 0.34f, top + size * 0.12f, top + size * 0.12f};
  for (int i = 1; i + 1 < 6; i++) {
    g.fillTriangle(px[0], py[0], px[i], py[i], px[i + 1], py[i + 1],
                    ICON_ACCENT);
  }
}

} // namespace

void draw(TFT_eSPI &gfx, int x, int y, int size, const char *category,
          bool isDay) {
  float cloudTop = size * 0.42f;

  if (strcmp(category, "clear") == 0) {
    if (isDay)
      sun(gfx, x, y, size, false);
    else
      moon(gfx, x, y, size, false);
  } else if (strcmp(category, "partly-cloudy") == 0) {
    if (isDay)
      sun(gfx, x, y, size, true);
    else
      moon(gfx, x, y, size, true);
    cloud(gfx, x, y, size, cloudTop, false, CLOUD_FILL);
  } else if (strcmp(category, "cloudy") == 0) {
    cloud(gfx, x, y, size, size * 0.22f, true, CLOUD_FILL);
  } else if (strcmp(category, "fog") == 0) {
    cloud(gfx, x, y, size, cloudTop, false, CLOUD_FILL);
    fogLines(gfx, x, y, size);
  } else if (strcmp(category, "drizzle") == 0) {
    cloud(gfx, x, y, size, cloudTop, false, CLOUD_FILL);
    rain(gfx, x, y, size, 2);
  } else if (strcmp(category, "rain") == 0) {
    cloud(gfx, x, y, size, cloudTop, false, STORM_CLOUD_FILL);
    rain(gfx, x, y, size, 3);
  } else if (strcmp(category, "freezing-rain") == 0) {
    cloud(gfx, x, y, size, cloudTop, false, CLOUD_FILL);
    rain(gfx, x, y, size, 2);
    snowflakeAt(gfx, x + size * 0.72f, y + size * 0.82f, size * 0.07f);
  } else if (strcmp(category, "snow") == 0) {
    cloud(gfx, x, y, size, cloudTop, false, CLOUD_FILL);
    snow(gfx, x, y, size);
  } else if (strcmp(category, "thunderstorm") == 0) {
    cloud(gfx, x, y, size, cloudTop, false, STORM_CLOUD_FILL);
    bolt(gfx, x, y, size);
  } else {
    cloud(gfx, x, y, size, size * 0.22f, true, CLOUD_FILL);
  }
}

} // namespace icons
