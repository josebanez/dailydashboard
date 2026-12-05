#include "settings.h"

#include <Preferences.h>

#include "config.h"
#include "secrets.h"

namespace settings {
namespace {

Preferences prefs;
constexpr const char *NAMESPACE = "dashboard";

// Clamps a little defensively against obviously-invalid values coming
// from the settings form (a stray negative refresh interval, an hour
// outside 0-23) rather than trusting free-text input verbatim.
int clamp(int value, int lo, int hi) {
  if (value < lo)
    return lo;
  if (value > hi)
    return hi;
  return value;
}

} // namespace

void begin() { prefs.begin(NAMESPACE, /*readOnly=*/false); }

String weatherApiKey() {
  String v = prefs.getString("weatherapi_key", "");
  return v.length() > 0 ? v : String(WEATHERAPI_KEY);
}

String icalUrl() {
  String v = prefs.getString("ical_url", "");
  return v.length() > 0 ? v : String(ICAL_URL);
}

// "us_holidays" predates the feed being configurable -- kept as the
// key so an existing checkbox setting carries over.
bool includeHolidays() {
  return prefs.isKey("us_holidays") ? prefs.getBool("us_holidays")
                                    : INCLUDE_HOLIDAYS;
}

String holidaysUrl() {
  String v = prefs.getString("holiday_url", "");
  return v.length() > 0 ? v : String(HOLIDAYS_URL);
}

bool showEmptyDays() {
  return prefs.isKey("show_empty") ? prefs.getBool("show_empty")
                                   : SHOW_EMPTY_DAYS;
}

bool demoEvents() {
  return prefs.isKey("demo_events") ? prefs.getBool("demo_events")
                                    : DEMO_EVENTS;
}

double latitude() {
  return prefs.isKey("latitude") ? prefs.getDouble("latitude") : LATITUDE;
}

double longitude() {
  return prefs.isKey("longitude") ? prefs.getDouble("longitude") : LONGITUDE;
}

int refreshMinutes() {
  return prefs.isKey("refresh_min") ? prefs.getInt("refresh_min")
                                    : REFRESH_MINUTES;
}

bool screenOffEnabled() {
  return prefs.isKey("screen_off_en") ? prefs.getBool("screen_off_en")
                                      : SCREEN_OFF_ENABLED;
}

int screenOffStartHour() {
  // "screen_off_st", not "screen_off_start" -- see settings.h's comment
  // on the 15-char NVS key limit; that longer name is why this value
  // used to silently refuse to save at all.
  return prefs.isKey("screen_off_st") ? prefs.getInt("screen_off_st")
                                      : SCREEN_OFF_START_HOUR;
}

int screenOffEndHour() {
  return prefs.isKey("screen_off_end") ? prefs.getInt("screen_off_end")
                                       : SCREEN_OFF_END_HOUR;
}

String timezone() {
  String v = prefs.getString("tz_posix", "");
  return v.length() > 0 ? v : String(TIMEZONE_POSIX);
}

void setWeatherApiKey(const String &key) { prefs.putString("weatherapi_key", key); }

void setIcalUrl(const String &url) { prefs.putString("ical_url", url); }

void setIncludeHolidays(bool value) { prefs.putBool("us_holidays", value); }

void setHolidaysUrl(const String &url) { prefs.putString("holiday_url", url); }

void setShowEmptyDays(bool value) { prefs.putBool("show_empty", value); }

void setDemoEvents(bool value) { prefs.putBool("demo_events", value); }

void setLatitude(double value) { prefs.putDouble("latitude", value); }

void setLongitude(double value) { prefs.putDouble("longitude", value); }

void setRefreshMinutes(int value) {
  prefs.putInt("refresh_min", clamp(value, 1, 24 * 60));
}

void setScreenOffEnabled(bool value) { prefs.putBool("screen_off_en", value); }

void setScreenOffStartHour(int value) {
  prefs.putInt("screen_off_st", clamp(value, 0, 23));
}

void setScreenOffEndHour(int value) {
  prefs.putInt("screen_off_end", clamp(value, 0, 23));
}

void setTimezone(const String &posixTz) { prefs.putString("tz_posix", posixTz); }

} // namespace settings
