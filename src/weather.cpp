#include "weather.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>

#include "tls.h"

namespace weather {

const ConditionInfo CONDITIONS[] = {
    {1000, "Sunny", "clear"},
    {1003, "Partly Cloudy", "partly-cloudy"},
    {1006, "Cloudy", "cloudy"},
    {1009, "Overcast", "cloudy"},
    {1012, "Haze", "fog"},
    {1015, "Dust Haze", "fog"},
    {1018, "Blowing Dust", "fog"},
    {1021, "Dust Storm", "fog"},
    {1024, "Sandstorm", "fog"},
    {1027, "Severe Sandstorm", "fog"},
    {1030, "Mist", "fog"},
    {1033, "Smoke", "fog"},
    {1036, "Smoky Haze", "fog"},
    {1039, "Smog", "fog"},
    {1042, "Severe Smog", "fog"},
    {1045, "Saharan Dust", "fog"},
    {1048, "Dust", "fog"},
    {1063, "Patchy Rain Possible", "drizzle"},
    {1066, "Patchy Snow Possible", "snow"},
    {1069, "Patchy Sleet Possible", "freezing-rain"},
    {1072, "Patchy Freezing Drizzle", "freezing-rain"},
    {1087, "Thundery Outbreaks Possible", "thunderstorm"},
    {1114, "Blowing Snow", "snow"},
    {1117, "Blizzard", "snow"},
    {1135, "Fog", "fog"},
    {1147, "Freezing Fog", "fog"},
    {1150, "Patchy Light Drizzle", "drizzle"},
    {1153, "Light Drizzle", "drizzle"},
    {1168, "Freezing Drizzle", "freezing-rain"},
    {1171, "Heavy Freezing Drizzle", "freezing-rain"},
    {1180, "Patchy Light Rain", "rain"},
    {1183, "Light Rain", "rain"},
    {1186, "Moderate Rain at Times", "rain"},
    {1189, "Moderate Rain", "rain"},
    {1192, "Heavy Rain at Times", "rain"},
    {1195, "Heavy Rain", "rain"},
    {1198, "Light Freezing Rain", "freezing-rain"},
    {1201, "Heavy Freezing Rain", "freezing-rain"},
    {1204, "Light Sleet", "freezing-rain"},
    {1207, "Moderate or Heavy Sleet", "freezing-rain"},
    {1210, "Patchy Light Snow", "snow"},
    {1213, "Light Snow", "snow"},
    {1216, "Patchy Moderate Snow", "snow"},
    {1219, "Moderate Snow", "snow"},
    {1222, "Patchy Heavy Snow", "snow"},
    {1225, "Heavy Snow", "snow"},
    {1237, "Ice Pellets", "freezing-rain"},
    {1240, "Light Rain Shower", "rain"},
    {1243, "Heavy Rain Shower", "rain"},
    {1246, "Torrential Rain Shower", "rain"},
    {1249, "Light Sleet Showers", "freezing-rain"},
    {1252, "Heavy Sleet Showers", "freezing-rain"},
    {1255, "Light Snow Showers", "snow"},
    {1258, "Heavy Snow Showers", "snow"},
    {1261, "Light Ice Pellet Showers", "freezing-rain"},
    {1264, "Heavy Ice Pellet Showers", "freezing-rain"},
    {1273, "Patchy Light Rain with Thunder", "thunderstorm"},
    {1276, "Rain with Thunder", "thunderstorm"},
    {1279, "Patchy Light Snow with Thunder", "thunderstorm"},
    {1282, "Snow with Thunder", "thunderstorm"},
};
const size_t CONDITIONS_COUNT = sizeof(CONDITIONS) / sizeof(CONDITIONS[0]);

void describe(int code, bool isDay, const char **description,
              const char **category) {
  for (size_t i = 0; i < CONDITIONS_COUNT; i++) {
    if (CONDITIONS[i].code == code) {
      *description = (code == 1000 && !isDay) ? "Clear"
                                              : CONDITIONS[i].description;
      *category = CONDITIONS[i].category;
      return;
    }
  }
  *description = "Unknown";
  *category = "cloudy";
}

namespace {

// Keep only the fields render.cpp actually needs -- the full response is
// large enough (hourly x 2 days) that parsing it unfiltered risks running
// out of heap on the S3. ArduinoJson skips everything not matched here
// while streaming, so memory use tracks the filtered shape, not the raw
// response.
bool buildFilter(JsonDocument &filter) {
  filter["location"]["name"] = true;
  filter["location"]["region"] = true;
  filter["location"]["country"] = true;

  JsonObject current = filter["current"].to<JsonObject>();
  current["temp_f"] = true;
  current["is_day"] = true;
  current["condition"]["code"] = true;

  JsonObject forecastday =
      filter["forecast"]["forecastday"].add<JsonObject>();
  forecastday["day"]["maxtemp_f"] = true;
  forecastday["day"]["mintemp_f"] = true;
  JsonObject hour = forecastday["hour"].add<JsonObject>();
  hour["time"] = true;
  hour["temp_f"] = true;
  hour["is_day"] = true;
  hour["condition"]["code"] = true;
  return true;
}

struct Hour {
  float temp;
  int code;
  bool isDay;
};

struct Segment {
  bool isDay;
  float tempMin, tempMax;
  // Representative code = most common among the segment's hours. With a
  // fixed handful of hours per segment, counting inline (no map) is fine.
  int codes[24];
  int codeCount[24];
  int distinctCodes = 0;

  void addHour(const Hour &h) {
    tempMin = min(tempMin, h.temp);
    tempMax = max(tempMax, h.temp);
    for (int i = 0; i < distinctCodes; i++) {
      if (codes[i] == h.code) {
        codeCount[i]++;
        return;
      }
    }
    if (distinctCodes < 24) {
      codes[distinctCodes] = h.code;
      codeCount[distinctCodes] = 1;
      distinctCodes++;
    }
  }

  int representativeCode() const {
    int best = 0;
    for (int i = 1; i < distinctCodes; i++) {
      if (codeCount[i] > codeCount[best])
        best = i;
    }
    return distinctCodes ? codes[best] : 0;
  }
};

} // namespace

Forecast fetch(double latitude, double longitude, const char *apiKey) {
  Forecast out;

  if (!apiKey || strlen(apiKey) == 0 ||
      strcmp(apiKey, "your-weatherapi.com-key") == 0) {
    out.error = "No weatherapi.com API key set -- see include/secrets.h";
    return out;
  }

  WiFiClientSecure client;
  tls::useTrustedRoots(client); // verify the server's certificate -- see
                                // tls.h

  HTTPClient http;
  char url[256];
  snprintf(url, sizeof(url),
           "https://api.weatherapi.com/v1/forecast.json?key=%s&q=%f,%f&"
           "days=2&aqi=no&alerts=no",
           apiKey, latitude, longitude);

  if (!http.begin(client, url)) {
    out.error = "HTTPClient begin() failed";
    return out;
  }
  int status = http.GET();
  if (status < 0) {
    // Never reached the server: no connection, or (since tls.h) a
    // certificate that didn't verify.
    out.error = "weatherapi.com connection failed: " +
                HTTPClient::errorToString(status);
    http.end();
    return out;
  }
  if (status != 200) {
    out.error = "weatherapi.com returned HTTP " + String(status);
    http.end();
    return out;
  }

  // NOT deserializeJson(doc, http.getStream(), ...): confirmed live on
  // hardware that it reliably fails with "EmptyInput" even on a real
  // 200 response with a real body (verified independently with curl --
  // same URL, same key, clean 200 and a full ~38KB JSON body). This is
  // a known ESP32 HTTPClient/WiFiClientSecure timing gap: right after
  // GET() returns, the TLS stream can briefly report nothing available
  // yet, and ArduinoJson's stream reader doesn't wait it out -- it just
  // reports empty. Buffering the whole body first via getString() sidesteps
  // the race entirely. The PSRAM this board has (BOARD_HAS_PSRAM in
  // platformio.ini) makes the ~40KB temporary allocation a non-issue.
  String body = http.getString();
  http.end();

  JsonDocument filter;
  buildFilter(filter);
  JsonDocument doc;
  DeserializationError err =
      deserializeJson(doc, body, DeserializationOption::Filter(filter));
  if (err) {
    out.error = String("JSON parse failed: ") + err.c_str();
    return out;
  }

  {
    String name = doc["location"]["name"] | "";
    String region = doc["location"]["region"] | "";
    String country = doc["location"]["country"] | "";
    bool us = country == "United States of America" || country == "USA" ||
              country == "United States";
    const String &second = (us && region.length()) ? region : country;
    out.location = name;
    if (second.length() && second != name) {
      if (name.length())
        out.location += ", ";
      out.location += second;
    }
  }

  JsonObject current = doc["current"];
  out.currentTemp = current["temp_f"] | 0.0f;
  out.currentIsDay = (current["is_day"] | 1) != 0;
  out.currentCode = current["condition"]["code"] | 1000;

  JsonArray forecastDays = doc["forecast"]["forecastday"];
  if (forecastDays.size() == 0) {
    out.error = "No forecast days in response";
    return out;
  }
  out.todayHigh = forecastDays[0]["day"]["maxtemp_f"] | out.currentTemp;
  out.todayLow = forecastDays[0]["day"]["mintemp_f"] | out.currentTemp;

  // Flatten all hours across the fetched days into one array.
  const size_t MAX_HOURS = 48;
  Hour hours[MAX_HOURS];
  size_t hourCount = 0;
  for (JsonObject day : forecastDays) {
    for (JsonObject h : day["hour"].as<JsonArray>()) {
      if (hourCount >= MAX_HOURS)
        break;
      hours[hourCount].temp = h["temp_f"] | 0.0f;
      hours[hourCount].code = h["condition"]["code"] | 1000;
      hours[hourCount].isDay = (h["is_day"] | 1) != 0;
      hourCount++;
    }
  }

  // There's no parsed current-hour index in the filtered response, so start
  // from the current is_day flag instead -- segment from hour 0, but skip
  // ahead to the first hour whose is_day matches `current`, which is
  // "now" to within an hour for a 24h/day grid starting at midnight.
  size_t start = 0;
  for (size_t i = 0; i < hourCount; i++) {
    if (hours[i].isDay == out.currentIsDay) {
      start = i;
      break;
    }
  }

  // Segment into contiguous same-is_day runs from `start` on.
  Segment segments[8];
  size_t segCount = 0;
  size_t i = start;
  while (i < hourCount && segCount < 8) {
    Segment &seg = segments[segCount];
    seg.isDay = hours[i].isDay;
    seg.tempMin = hours[i].temp;
    seg.tempMax = hours[i].temp;
    seg.distinctCodes = 0;
    while (i < hourCount && hours[i].isDay == seg.isDay) {
      seg.addHour(hours[i]);
      i++;
    }
    segCount++;
  }

  auto findAfter = [&](bool wantDay, int after) -> int {
    for (int idx = after + 1; idx < (int)segCount; idx++) {
      if (segments[idx].isDay == wantDay)
        return idx;
    }
    return -1;
  };

  int tonightIdx = findAfter(false, -1);
  int tomorrowIdx = tonightIdx >= 0 ? findAfter(true, tonightIdx) : -1;
  int tomorrowNightIdx = tomorrowIdx >= 0 ? findAfter(false, tomorrowIdx) : -1;

  auto makePeriod = [&](const char *name, int idx, bool isLow) -> Period {
    Period p;
    if (idx < 0) {
      p.valid = false;
      return p;
    }
    const Segment &seg = segments[idx];
    p.name = name;
    p.temp = isLow ? seg.tempMin : seg.tempMax;
    p.isLow = isLow;
    p.code = seg.representativeCode();
    p.valid = true;
    return p;
  };

  out.periods[0] = makePeriod("Tonight", tonightIdx, true);
  out.periods[1] = makePeriod("Tomorrow", tomorrowIdx, false);
  out.periods[2] = makePeriod("Tomorrow Night", tomorrowNightIdx, true);

  out.ok = true;
  return out;
}

} // namespace weather
