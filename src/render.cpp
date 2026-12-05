#include "render.h"

#include "qrcodegen.h" // vendored, not lib_deps -- see tools/README.md

#include "config.h"
#include "fonts.h"
#include "icons.h"

namespace render {
namespace {

// All pixel sizes below are in E1001 pixels, scaled to the panel by
// px() -- see board.h.
using board::px;

constexpr uint16_t BLACK = board::SHADE_BLACK;
constexpr uint16_t WHITE = board::SHADE_WHITE;
// Reserved strip at the bottom of each column for the footer line (left:
// last-updated timestamp; right: device IP) -- kept clear of the normal
// content bound checks below so the footer never overlaps the last
// period/event row.
constexpr int FOOTER_H = px(20);

// Divider/separator thickness: 1px on the E1001, 2px on the E1003 so
// rules don't vanish at its higher pixel density.
constexpr int LINE_W = px(1) > 0 ? px(1) : 1;

void hLine(TFT_eSPI &gfx, int x0, int x1, int y) {
  gfx.fillRect(x0, y, x1 - x0 + 1, LINE_W, BLACK);
}

// "Last updated 10/3 2:45 PM" -- strips the leading zero off the hour,
// since strftime's %I always zero-pads to 2 digits.
void formatLastUpdated(const struct tm &now, char *out, size_t outSize) {
  char buf[40];
  strftime(buf, sizeof(buf), "Last updated %m/%d %I:%M %p", &now);
  char *sp = strstr(buf, " 0");
  if (sp)
    memmove(sp + 1, sp + 2, strlen(sp + 2) + 1);
  snprintf(out, outSize, "%s", buf);
}

// Vertical center of the footer line. Both columns' footers use middle
// datums on this line (rather than BC_DATUM at the very bottom) so the
// right column's battery icon can be centered against its text.
int footerMidY(TFT_eSPI &gfx) {
  gfx.setFreeFont(FONT_REGULAR_7);
  return HEIGHT - MARGIN - gfx.fontHeight() / 2;
}

void drawFooter(TFT_eSPI &gfx, int centerX, const char *text) {
  int midY = footerMidY(gfx);
  gfx.setTextColor(BLACK, WHITE);
  gfx.setTextDatum(MC_DATUM);
  gfx.drawString(text, centerX, midY);
}

// Left column only: one 7pt line ("Weather for Seattle, Washington")
// directly above the footer, so a mistyped lat/lon shows up as the
// wrong town. drawWeather() shrinks its content area by PLACE_H when
// there's a name to show. Worst case (two-line 16pt condition + three
// outlook rows) that leaves exactly the 52px minimum row height --
// measured, not guessed: rows end at y=423, this line starts at 426.
constexpr int PLACE_H = px(20);

void drawPlaceLine(TFT_eSPI &gfx, int centerX, int maxWidth,
                    const String &place) {
  if (place.isEmpty())
    return;
  gfx.setFreeFont(FONT_REGULAR_7);
  String text = "Weather for " + place;
  if (gfx.textWidth(text) > maxWidth)
    text = place; // drop the prefix before truncating the name itself
  while (text.length() > 1 && gfx.textWidth(text + "...") > maxWidth)
    text.remove(text.length() - 1);
  if (text != place && !text.startsWith("Weather for "))
    text += "...";
  gfx.setTextColor(BLACK, WHITE);
  gfx.setTextDatum(MC_DATUM);
  gfx.drawString(text, centerX, footerMidY(gfx) - PLACE_H);
}

// Battery outline with one bar per 25% -- the bar count carries the
// meaning, the percent label next to it just confirms it.
constexpr int BATT_W = px(26), BATT_H = px(12); // body, including outline
constexpr int BATT_NUB_W = px(3), BATT_NUB_H = px(6);
constexpr int BATT_BAR_W = px(4), BATT_BAR_GAP = px(2); // 4 bars + 3 gaps
constexpr int BATT_LINE = px(1); // outline thickness; bars inset 2x this

void drawBatteryIcon(TFT_eSPI &gfx, int x, int midY, int percent) {
  int top = midY - BATT_H / 2;
  for (int i = 0; i < BATT_LINE; i++)
    gfx.drawRect(x + i, top + i, BATT_W - 2 * i, BATT_H - 2 * i, BLACK);
  gfx.fillRect(x + BATT_W, midY - BATT_NUB_H / 2, BATT_NUB_W, BATT_NUB_H,
               BLACK);
  int bars = percent / 25;
  for (int i = 0; i < bars; i++)
    gfx.fillRect(x + 2 * BATT_LINE + i * (BATT_BAR_W + BATT_BAR_GAP),
                 top + 2 * BATT_LINE, BATT_BAR_W, BATT_H - 4 * BATT_LINE,
                 BLACK);
}

// Right column's footer: settings URL, then (if readable) the battery
// icon + label, centered together as one group.
void drawScheduleFooter(TFT_eSPI &gfx, int centerX, const char *url,
                         const BatteryReading &battery) {
  if (!battery.valid) {
    drawFooter(gfx, centerX, url);
    return;
  }
  constexpr int urlGap = px(16), iconGap = px(6);
  char label[16];
  if (battery.percent > 0)
    snprintf(label, sizeof(label), "%d%%", battery.percent);
  else
    snprintf(label, sizeof(label), "Low - plug in");

  int midY = footerMidY(gfx);
  int iconW = BATT_W + BATT_NUB_W;
  int total = gfx.textWidth(url) + urlGap + iconW + iconGap + gfx.textWidth(label);
  int x = centerX - total / 2;

  gfx.setTextColor(BLACK, WHITE);
  gfx.setTextDatum(ML_DATUM);
  gfx.drawString(url, x, midY);
  x += gfx.textWidth(url) + urlGap;
  drawBatteryIcon(gfx, x, midY, battery.percent);
  x += iconW + iconGap;
  gfx.drawString(label, x, midY);
}

// Backslash-escapes ';', ',', ':', '"', '\' per the WIFI: QR payload
// spec (https://github.com/zxing/zxing/wiki/Barcode-Contents -- "Wi-Fi
// Network config"). AP_NAME is a fixed constant with none of these, but
// a custom SETUP_AP_PASSWORD from secrets.h could contain them, and an
// unescaped one would silently corrupt the generated QR code's meaning.
void escapeForWifiQr(const char *in, char *out, size_t outSize) {
  size_t o = 0;
  for (const char *p = in; *p && o + 2 < outSize; p++) {
    if (*p == ';' || *p == ',' || *p == ':' || *p == '\\' || *p == '"')
      out[o++] = '\\';
    out[o++] = *p;
  }
  out[o] = '\0';
}

// Draws a QR code for `text`, its top edge at `topY` and horizontally
// centered on `centerX`. Fixed at QR version 6 (41x41 modules, ECC
// level LOW) -- comfortably covers the longest WIFI: string this
// project generates (fixed SSID + up to a 32-char custom password; both
// verified against the real encoder, not just assumed to fit -- see the
// commit/PR that added this), and a fixed version keeps both buffers a
// compile-time constant size.
void drawQRCode(TFT_eSPI &gfx, const char *text, int centerX, int topY,
                 int moduleSize) {
  constexpr int QR_VERSION = 6;
  constexpr size_t QR_BUF_LEN = qrcodegen_BUFFER_LEN_FOR_VERSION(QR_VERSION);
  uint8_t tempBuffer[QR_BUF_LEN];
  uint8_t qrcode[QR_BUF_LEN];
  bool ok = qrcodegen_encodeText(text, tempBuffer, qrcode,
                                  qrcodegen_Ecc_LOW, QR_VERSION, QR_VERSION,
                                  qrcodegen_Mask_AUTO, false);
  if (!ok) {
    gfx.setFreeFont(FONT_REGULAR_10);
    gfx.setTextDatum(TC_DATUM);
    gfx.drawString("(QR code too long to generate)", centerX, topY);
    return;
  }
  int size = qrcodegen_getSize(qrcode);
  int originX = centerX - (size * moduleSize) / 2;
  for (int qy = 0; qy < size; qy++) {
    for (int qx = 0; qx < size; qx++) {
      if (qrcodegen_getModule(qrcode, qx, qy)) {
        gfx.fillRect(originX + qx * moduleSize, topY + qy * moduleSize,
                     moduleSize, moduleSize, BLACK);
      }
    }
  }
}

// Draws "Today is <Weekday>" (max size that fits "Today is Wednesday" in
// the 320px column -- see tools/README.md for how 15pt/13pt were chosen),
// then the onboard sensor's temp/humidity reading below it, labeled
// "Inside" so it doesn't read as the outdoor forecast, both centered.
// Returns the y where weather content should start. The date lives in
// the schedule column's header ("Schedule for <date>"). Kept to one compact line (measured
// ~160px against the 288px budget at this size) rather than a separate
// label line above it -- that version took up too much vertical room.
int drawTodayHeader(TFT_eSPI &gfx, const struct tm &now,
                     const IndoorReading &indoor) {
  int centerX = DIVIDER_X / 2;
  int y = MARGIN;

  gfx.setTextColor(BLACK, WHITE);
  gfx.setTextDatum(TC_DATUM);

  char dayText[32];
  strftime(dayText, sizeof(dayText), "Today is %A", &now);
  gfx.setFreeFont(FONT_BOLD_15);
  gfx.drawString(dayText, centerX, y);
  y += gfx.fontHeight() + px(4);

  gfx.setFreeFont(FONT_REGULAR_10);
  char line[32];
  if (indoor.valid) {
    snprintf(line, sizeof(line), "%.0f\xC2\xB0""F \xC2\xB7 %.0f%% Inside",
              indoor.tempF, indoor.humidityPct);
  } else {
    snprintf(line, sizeof(line), "Unavailable Inside");
  }
  gfx.drawString(line, centerX, y);
  y += gfx.fontHeight() + px(8);

  hLine(gfx, MARGIN, DIVIDER_X - MARGIN, y);
  return y + px(10);
}

// Greedy word-wrap against the *current* free font (caller must
// setFreeFont before calling, since textWidth() measures whatever font is
// active). Fills up to `maxLines`
// lines of at most 63 chars each; returns how many it used.
int wrapText(TFT_eSPI &gfx, const char *text, int maxWidth,
             char lines[][64], int maxLines) {
  int lineCount = 0;
  char current[64] = "";
  const char *p = text;
  while (*p && lineCount < maxLines) {
    while (*p == ' ')
      p++;
    char word[64];
    int wi = 0;
    while (*p && *p != ' ' && wi < (int)sizeof(word) - 1)
      word[wi++] = *p++;
    word[wi] = '\0';
    if (wi == 0)
      break;

    char trial[128];
    if (current[0])
      snprintf(trial, sizeof(trial), "%s %s", current, word);
    else
      snprintf(trial, sizeof(trial), "%s", word);

    if (current[0] == '\0' || gfx.textWidth(trial) <= maxWidth) {
      strncpy(current, trial, sizeof(current) - 1);
      current[sizeof(current) - 1] = '\0';
    } else {
      strncpy(lines[lineCount++], current, 63);
      lines[lineCount - 1][63] = '\0';
      strncpy(current, word, sizeof(current) - 1);
      current[sizeof(current) - 1] = '\0';
    }
  }
  if (current[0] && lineCount < maxLines) {
    strncpy(lines[lineCount++], current, 63);
    lines[lineCount - 1][63] = '\0';
  }
  return lineCount;
}

// Current conditions (icon + temp + high/low + description) and the
// Tonight/Tomorrow/Tomorrow Night outlook, sized for the 320px column. The
// description gets its own full-width line under the icon row, in bold:
// at 20pt (same as the temperature) when it fits the 288px column on one
// line, which covers 30 of the 61 conditions in weather.cpp including all
// the common ones (Sunny/Clear/Cloudy/Light Rain/...); otherwise at 16pt,
// word-wrapped to at most two lines. Measured against the glyph tables,
// 16pt is the largest bold size where every condition wraps to two lines
// (17pt needs three for one of them); an 18pt middle tier was considered
// but would only have caught one condition. The room for the worst-case
// two lines comes from the outlook rows being two lines each (name +
// temp, then condition) instead of three, and the 8px gaps around the
// divider above them: worst case leaves ~59px per row against the ~52px
// a row needs -- or exactly 52px once the place-name line (PLACE_H)
// takes its 20px. Anything else added to this column won't fit.
void drawWeather(TFT_eSPI &gfx, const weather::Forecast &fc, int top,
                  const struct tm &now) {
  int left = MARGIN;
  int right = DIVIDER_X - MARGIN;
  int bottom = HEIGHT - MARGIN - FOOTER_H;
  int iconSize = px(60);

  char lastUpdated[40];
  formatLastUpdated(now, lastUpdated, sizeof(lastUpdated));
  int footerCenterX = DIVIDER_X / 2;
  if (fc.ok && fc.location.length()) {
    bottom -= PLACE_H;
    drawPlaceLine(gfx, footerCenterX, right - left, fc.location);
  }

  if (!fc.ok) {
    gfx.setFreeFont(FONT_REGULAR_10);
    gfx.setTextDatum(TL_DATUM);
    gfx.setTextColor(BLACK, WHITE);
    gfx.drawString("Weather unavailable:", left, top);
    gfx.drawString(fc.error.c_str(), left, top + gfx.fontHeight() + px(4));
    drawFooter(gfx, footerCenterX, lastUpdated);
    return;
  }

  const char *desc, *cat;
  weather::describe(fc.currentCode, fc.currentIsDay, &desc, &cat);
  icons::draw(gfx, left, top, iconSize, cat, fc.currentIsDay);

  int textX = left + iconSize + px(16);
  gfx.setTextColor(BLACK, WHITE);
  gfx.setTextDatum(TL_DATUM);

  gfx.setFreeFont(FONT_BOLD_20);
  char tempText[16];
  snprintf(tempText, sizeof(tempText), "%.0f°F", fc.currentTemp);
  int tempY = top + (iconSize - gfx.fontHeight()) / 2;
  gfx.drawString(tempText, textX, tempY);
  int tempBottom = tempY + gfx.fontHeight();
  int tempWidth = gfx.textWidth(tempText);

  gfx.setFreeFont(FONT_REGULAR_10);
  int hlX = textX + tempWidth + px(12);
  int hlLineH = gfx.fontHeight() + px(2);
  int hlY = top + (iconSize - hlLineH * 2) / 2;
  char hiText[16], loText[16];
  snprintf(hiText, sizeof(hiText), "Hi %.0f°F", fc.todayHigh);
  snprintf(loText, sizeof(loText), "Lo %.0f°F", fc.todayLow);
  gfx.drawString(hiText, hlX, hlY);
  gfx.drawString(loText, hlX, hlY + hlLineH);
  int hlBottom = hlY + hlLineH * 2;

  gfx.setFreeFont(FONT_BOLD_20);
  if (gfx.textWidth(desc) > right - left)
    gfx.setFreeFont(FONT_BOLD_16);
  char descLines[2][64];
  int descLineCount = wrapText(gfx, desc, right - left, descLines, 2);
  int descLineH = gfx.fontHeight();
  int descY = max(top + iconSize, max(tempBottom, hlBottom)) + px(8);
  for (int l = 0; l < descLineCount; l++)
    gfx.drawString(descLines[l], left, descY + l * descLineH);
  int descBottom = descY + descLineCount * descLineH;

  int dividerY = descBottom + px(8);
  hLine(gfx, left, right, dividerY);

  int rowTop = dividerY + px(8);
  int periodIconSize = px(40);
  int validPeriods = 0;
  for (auto &p : fc.periods)
    if (p.valid)
      validPeriods++;
  if (validPeriods == 0) {
    drawFooter(gfx, footerCenterX, lastUpdated);
    return;
  }
  // Two lines per row: the period name in bold 8pt with the temp (10pt)
  // right-aligned on the same baseline, then the condition at 12pt
  // (10pt for the 8 of 60 conditions too wide for the 238px text
  // column). Content is ~47px; the last 6px of each row holds the
  // separator, so the 52px minimum row still fits.
  int rowH = max((bottom - rowTop) / validPeriods, px(52));

  int rowIndex = 0;
  for (auto &p : fc.periods) {
    if (!p.valid)
      continue;
    int y = rowTop + rowIndex * rowH;
    bool isDay = strcmp(p.name, "Tomorrow") == 0;
    const char *pDesc, *pCat;
    weather::describe(p.code, isDay, &pDesc, &pCat);

    // Line 1 ascends 15px (10pt temp) to its baseline; line 2 starts
    // 22px down so line 1's descenders clear it, and its 12pt glyphs
    // reach 25px below that.
    const int line1Ascent = px(15), line2Top = px(22),
              blockH = line2Top + px(25);
    int contentH = rowH - px(6);
    int textY = y + (contentH - blockH) / 2;
    int baseline = textY + line1Ascent;
    icons::draw(gfx, left, y + (contentH - periodIconSize) / 2,
                periodIconSize, pCat, isDay);

    int rowTextX = left + periodIconSize + px(10);
    gfx.setFreeFont(FONT_BOLD_8);
    gfx.setTextDatum(L_BASELINE);
    gfx.drawString(p.name, rowTextX, baseline);

    gfx.setFreeFont(FONT_REGULAR_10);
    char label[24];
    snprintf(label, sizeof(label), "%s %.0f°F", p.isLow ? "Lo" : "Hi",
             p.temp);
    gfx.setTextDatum(R_BASELINE);
    gfx.drawString(label, right, baseline);
    gfx.setTextDatum(TL_DATUM);

    // 12pt fits 52 of the 60 conditions; the rest (e.g. "Moderate Rain
    // at Times", "Heavy Ice Pellet Showers") drop to 10pt, which fits all
    // but the three longest -- those fall further to 7pt.
    gfx.setFreeFont(FONT_REGULAR_12);
    if (gfx.textWidth(pDesc) > right - rowTextX)
      gfx.setFreeFont(FONT_REGULAR_10);
    if (gfx.textWidth(pDesc) > right - rowTextX)
      gfx.setFreeFont(FONT_REGULAR_7);
    gfx.drawString(pDesc, rowTextX, textY + line2Top);

    if (rowIndex < validPeriods - 1) {
      int sepY = y + rowH - px(6);
      hLine(gfx, left, right, sepY);
    }
    rowIndex++;
  }

  drawFooter(gfx, footerCenterX, lastUpdated);
}

// Local midnight of t's day. tm_isdst = -1 lets mktime() pick the
// right offset, so a DST switch between t and midnight can't shift it.
time_t startOfDay(time_t t) {
  struct tm d;
  localtime_r(&t, &d);
  d.tm_hour = 0;
  d.tm_min = 0;
  d.tm_sec = 0;
  d.tm_isdst = -1;
  return mktime(&d);
}

// Midnight of the following day -- via tm_mday rather than +86400, which
// lands on 11 PM/1 AM across a DST switch.
time_t nextDay(time_t day) {
  struct tm d;
  localtime_r(&day, &d);
  d.tm_mday += 1;
  d.tm_isdst = -1;
  return mktime(&d);
}

// Right column: event list grouped by day. See calendar_feed.h for what's scoped out (recurrence).
void drawSchedule(TFT_eSPI &gfx, const calendar_feed::Schedule &schedule,
                   bool showEmptyDays, const struct tm &now,
                   const BatteryReading &battery, const char *deviceIp,
                   const char *webPassword) {
  int left = DIVIDER_X + MARGIN;
  int right = WIDTH - MARGIN;
  int bottom = HEIGHT - MARGIN - FOOTER_H;

  gfx.setTextColor(BLACK, WHITE);
  gfx.setTextDatum(TL_DATUM);

  char headerText[48];
  strftime(headerText, sizeof(headerText), "Schedule for %b %d, %Y", &now);
  gfx.setFreeFont(FONT_BOLD_15);
  gfx.drawString(headerText, left, MARGIN);
  int y = MARGIN + gfx.fontHeight() + px(4);

  if (schedule.isSample || schedule.isDemo) {
    gfx.setFreeFont(FONT_REGULAR_7);
    gfx.drawString(schedule.isDemo
                       ? "(demo events -- turn off on the settings page)"
                       : "(sample events -- set ICAL_URL in secrets.h)",
                   left, y);
    y += gfx.fontHeight() + px(4);
  }

  hLine(gfx, left, right, y);
  y += px(12);

  // IP + settings-page password only; how to reach the page (press
  // KEY0 first -- it's asleep otherwise) is on a label on the device.
  // A non-IP deviceIp ("not connected") is shown as-is, no password.
  char settingsUrlFooter[64];
  if (isdigit((unsigned char)deviceIp[0]))
    snprintf(settingsUrlFooter, sizeof(settingsUrlFooter),
             "%s   Password: %s", deviceIp, webPassword);
  else
    snprintf(settingsUrlFooter, sizeof(settingsUrlFooter), "%s", deviceIp);
  int footerCenterX = DIVIDER_X + (WIDTH - DIVIDER_X) / 2;

  if (schedule.count == 0 && !showEmptyDays) {
    gfx.setFreeFont(FONT_REGULAR_10);
    gfx.drawString("Nothing scheduled.", left, y);
    drawScheduleFooter(gfx, footerCenterX, settingsUrlFooter, battery);
    return;
  }

  struct tm todayTm = now;
  todayTm.tm_hour = 0;
  todayTm.tm_min = 0;
  todayTm.tm_sec = 0;
  todayTm.tm_isdst = -1;
  time_t today = mktime(&todayTm);

  constexpr int timeColWidth = px(90);
  // Gap between the time column and the event name -- without it there's
  // essentially zero visible space ("10:00 AM" alone measures ~89px,
  // right up against timeColWidth's 90px).
  constexpr int timeTextGap = px(10);
  constexpr int rowMinH = px(36);
  constexpr int dayHeaderMinH = px(28);

  // Draws one event row; false (and nothing drawn) if it doesn't fit.
  auto drawEventRow = [&](const calendar_feed::Event &e) {
    gfx.setFreeFont(FONT_REGULAR_10);
    char lines[3][64];
    int lineCount = wrapText(gfx, e.summary,
                              right - left - timeColWidth - timeTextGap,
                              lines, 3);
    int lineH = gfx.fontHeight() + px(2);
    int rowH = max(rowMinH, lineCount * lineH + px(8));
    if (y + rowH > bottom)
      return false;

    char timeStr[16];
    calendar_feed::timeLabel(e, timeStr, sizeof(timeStr));
    gfx.setFreeFont(FONT_BOLD_10);
    gfx.drawString(timeStr, left, y);

    gfx.setFreeFont(FONT_REGULAR_10);
    int ty = y;
    for (int l = 0; l < lineCount; l++) {
      gfx.drawString(lines[l], left + timeColWidth + timeTextGap, ty);
      ty += lineH;
    }

    y += rowH;
    hLine(gfx, left, right, y - px(6));
    return true;
  };

  // With showEmptyDays, walk every day from today; otherwise jump
  // straight to each event's day. Either way, stop once out of room.
  // A feed cut off at MAX_EVENTS may have more events past the last one
  // we hold, so empty days aren't listed beyond it -- they might not be.
  bool truncated = schedule.truncated;
  int i = 0;
  time_t day = today;
  while (true) {
    if (i >= schedule.count && (!showEmptyDays || truncated))
      break;
    if (!showEmptyDays)
      day = startOfDay(schedule.events[i].start);
    // events[] starts at today (calendar_feed's fetch window), but <=
    // keeps anything earlier from stalling the walk.
    bool hasEvents =
        i < schedule.count && startOfDay(schedule.events[i].start) <= day;
    // An empty day's header and its one row go together or not at all.
    if (y + dayHeaderMinH + (hasEvents ? 0 : rowMinH) > bottom)
      break;

    char label[32];
    calendar_feed::dayLabel(day, today, label, sizeof(label));
    gfx.setFreeFont(FONT_BOLD_10);
    gfx.drawString(label, left, y);
    y += gfx.fontHeight() + px(6);

    if (!hasEvents) {
      gfx.setFreeFont(FONT_REGULAR_10);
      gfx.drawString("No events on the schedule.", left, y);
      y += rowMinH;
      hLine(gfx, left, right, y - px(6));
    }
    bool full = false;
    while (i < schedule.count &&
           startOfDay(schedule.events[i].start) <= day) {
      if (!drawEventRow(schedule.events[i])) {
        full = true;
        break;
      }
      i++;
    }
    if (full)
      break;
    day = nextDay(day);
  }

  drawScheduleFooter(gfx, footerCenterX, settingsUrlFooter, battery);
}

} // namespace

void drawDashboard(TFT_eSPI &gfx, const weather::Forecast &forecast,
                    const calendar_feed::Schedule &schedule,
                    bool showEmptyDays, const struct tm &now,
                    const IndoorReading &indoor,
                    const BatteryReading &battery, const char *deviceIp,
                    const char *webPassword) {
  gfx.fillScreen(WHITE);
  int weatherTop = drawTodayHeader(gfx, now, indoor);
  drawWeather(gfx, forecast, weatherTop, now);
  drawSchedule(gfx, schedule, showEmptyDays, now, battery, deviceIp,
               webPassword);
  gfx.fillRect(DIVIDER_X, 0, LINE_W, HEIGHT, BLACK);
}

void drawProvisioning(TFT_eSPI &gfx, const char *apSsid,
                       const char *apPassword, const char *ip) {
  gfx.fillScreen(WHITE);
  gfx.setTextColor(BLACK, WHITE);
  gfx.setTextDatum(TC_DATUM);

  gfx.setFreeFont(FONT_BOLD_20);
  gfx.drawString("Wi-Fi Setup Needed", WIDTH / 2, px(40));
  int contentTop = px(40) + gfx.fontHeight() + px(30);

  // Left half: the network to join, typed out -- for anyone whose
  // phone/computer doesn't offer to scan a code, or who'd rather not.
  int leftX = WIDTH / 4;
  int y = contentTop;

  gfx.setFreeFont(FONT_REGULAR_13);
  gfx.drawString("Join this Wi-Fi network:", leftX, y);
  y += gfx.fontHeight() + px(14);

  gfx.setFreeFont(FONT_BOLD_20);
  gfx.drawString(apSsid, leftX, y);
  y += gfx.fontHeight() + px(20);

  gfx.setFreeFont(FONT_REGULAR_13);
  gfx.drawString("Password:", leftX, y);
  y += gfx.fontHeight() + px(4);
  gfx.setFreeFont(FONT_BOLD_20);
  gfx.drawString(apPassword, leftX, y);
  y += gfx.fontHeight() + px(40);

  gfx.setFreeFont(FONT_REGULAR_13);
  gfx.drawString("If a setup page doesn't open", leftX, y);
  y += gfx.fontHeight() + px(4);
  gfx.drawString("automatically, open:", leftX, y);
  y += gfx.fontHeight() + px(16);

  gfx.setFreeFont(FONT_BOLD_15);
  char url[48];
  snprintf(url, sizeof(url), "http://%s", ip);
  gfx.drawString(url, leftX, y);

  // Right half: the same network as a QR code, for a camera-based
  // "join network" shortcut (most phones recognize this WIFI: payload
  // directly from the camera app, no separate scanner needed).
  int rightX = WIDTH * 3 / 4;
  int qy = contentTop;

  gfx.setFreeFont(FONT_REGULAR_13);
  gfx.drawString("Or scan to join:", rightX, qy);
  qy += gfx.fontHeight() + px(20);

  char ssidEsc[40], passEsc[40];
  escapeForWifiQr(apSsid, ssidEsc, sizeof(ssidEsc));
  escapeForWifiQr(apPassword, passEsc, sizeof(passEsc));
  char wifiPayload[96];
  snprintf(wifiPayload, sizeof(wifiPayload), "WIFI:T:WPA;S:%s;P:%s;;",
           ssidEsc, passEsc);
  drawQRCode(gfx, wifiPayload, rightX, qy, px(6));
}

void drawProvisioningSaving(TFT_eSPI &gfx) {
  gfx.fillScreen(WHITE);
  gfx.setTextColor(BLACK, WHITE);
  gfx.setTextDatum(MC_DATUM);
  int centerX = WIDTH / 2, centerY = HEIGHT / 2;

  gfx.setFreeFont(FONT_BOLD_20);
  gfx.drawString("Saving Wi-Fi Settings...", centerX, centerY - px(20));

  gfx.setFreeFont(FONT_REGULAR_13);
  gfx.drawString("Connecting...", centerX, centerY + px(30));
}

void drawSetupPaused(TFT_eSPI &gfx) {
  gfx.fillScreen(WHITE);
  gfx.setTextColor(BLACK, WHITE);
  gfx.setTextDatum(MC_DATUM);
  int centerX = WIDTH / 2, centerY = HEIGHT / 2;

  gfx.setFreeFont(FONT_BOLD_20);
  gfx.drawString("Wi-Fi Setup Paused", centerX, centerY - px(50));

  gfx.setFreeFont(FONT_REGULAR_13);
  gfx.drawString("Turned off to save battery.", centerX, centerY + px(5));
  gfx.drawString("Press KEY0 to start Wi-Fi setup again.", centerX,
                 centerY + px(45));
}

} // namespace render
