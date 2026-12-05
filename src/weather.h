// Fetch and summarize a weather forecast from weatherapi.com.
// Builds three outlook periods (Tonight, Tomorrow, Tomorrow Night) by
// grouping the hourly forecast into contiguous day/night segments.
#pragma once

#include <Arduino.h>

namespace weather {

// weatherapi.com condition codes -> (short description, icon category).
// See
// https://www.weatherapi.com/docs/weather_conditions.json
struct ConditionInfo {
  int code;
  const char *description;
  const char *category;
};
extern const ConditionInfo CONDITIONS[];
extern const size_t CONDITIONS_COUNT;

// Returns description/category for a code, or ("Unknown", "cloudy") if
// not in the table. The table
// holds weatherapi.com's daytime text; at night (isDay false) code 1000
// reads "Clear" instead of "Sunny", matching the API's own night text --
// the only code whose wording differs between day and night.
void describe(int code, bool isDay, const char **description,
              const char **category);

struct Period {
  const char *name; // "Tonight" / "Tomorrow" / "Tomorrow Night"
  float temp;
  bool isLow;
  int code;
  bool valid = false;
};

struct Forecast {
  float currentTemp = 0;
  int currentCode = 0;
  bool currentIsDay = true;
  float todayHigh = 0;
  float todayLow = 0;
  Period periods[3]; // Tonight, Tomorrow, Tomorrow Night (some may be !valid)
  // weatherapi.com's name for the place it resolved lat/lon to, e.g.
  // "Seattle, Washington" (US: city + state) or "Paris, France" (else:
  // city + country). Shown above the left footer so a mistyped location
  // (swapped lat/lon, dropped minus sign) is obvious. May be empty.
  String location;
  bool ok = false;
  String error; // set when ok is false
};

// Blocking HTTPS fetch + parse. Requires WiFi already connected.
Forecast fetch(double latitude, double longitude, const char *apiKey);

} // namespace weather
