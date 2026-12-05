// Persistent (NVS-backed) storage for the settings the settings page
// (settings_server.h) can change at runtime: the weatherapi.com key, the
// calendar iCal URL, the holidays feed, empty-day display, demo events, location, refresh interval,
// quiet hours, and timezone. config.h/secrets.h's values are
// the fallback default when nothing's been saved here yet -- same
// precedence pattern provisioning.h uses for WiFi credentials (try the
// explicit thing, fall back to the stored thing).
//
// NVS key names (the strings passed to Preferences, in settings.cpp)
// must be 15 characters or fewer -- ESP-IDF's NVS_KEY_NAME_MAX_SIZE is
// 16 *including* the null terminator. Go over and `prefs.putInt()`
// silently does nothing (no crash, no exception), so `isKey()` is
// permanently false afterward and the value looks like it's "resetting
// to default" on every save -- which is exactly what happened here with
// the original `screen_off_start` key (16 chars) before it was renamed.
// If a value you add here won't stick, check this first.
#pragma once

#include <Arduino.h>

namespace settings {

void begin();

String weatherApiKey();
String icalUrl();
bool includeHolidays();
// The holidays feed's URL (HOLIDAYS_URL in config.h unless set).
String holidaysUrl();
// List days with no events too ("No events on the schedule.").
bool showEmptyDays();
// Show calendar_feed::demoEvents() instead of the real feeds.
bool demoEvents();
double latitude();
double longitude();
int refreshMinutes();
bool screenOffEnabled();
int screenOffStartHour();
int screenOffEndHour();
// POSIX TZ rule string (e.g. "EST5EDT,M3.2.0,M11.1.0"), not a bare
// offset -- see config.h's TIMEZONE_POSIX comment for why.
String timezone();

void setWeatherApiKey(const String &key);
void setIcalUrl(const String &url);
void setIncludeHolidays(bool value);
void setHolidaysUrl(const String &url);
void setShowEmptyDays(bool value);
void setDemoEvents(bool value);
void setLatitude(double value);
void setLongitude(double value);
void setRefreshMinutes(int value);
void setScreenOffEnabled(bool value);
void setScreenOffStartHour(int value);
void setScreenOffEndHour(int value);
void setTimezone(const String &posixTz);

} // namespace settings
