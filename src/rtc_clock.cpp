#include "rtc_clock.h"

#include <Arduino.h>
#include <Wire.h>

namespace rtc_clock {
namespace {

constexpr uint8_t ADDR = 0x51;
// Register map (PCF8563 datasheet, section 8): control_status_1, then
// seconds..years as BCD starting at 0x02.
constexpr uint8_t REG_CONTROL_1 = 0x00;
constexpr uint8_t REG_SECONDS = 0x02;
constexpr uint8_t VL_BIT = 0x80; // in seconds: clock integrity lost

bool present = false;

uint8_t fromBcd(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }
uint8_t toBcd(int v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

// Same closed-form UTC conversion as calendar_feed.cpp's utcMktime()
// (timegm() isn't in this toolchain's newlib -- see the comment there).
time_t utcFromFields(int year, int month, int day, int hour, int min,
                     int sec) {
  int y = year - (month <= 2);
  int64_t era = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe = static_cast<unsigned>(y - era * 400);
  unsigned doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
  unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  int64_t days = era * 146097 + static_cast<int64_t>(doe) - 719468;
  return (time_t)(days * 86400 + hour * 3600 + min * 60 + sec);
}

} // namespace

bool begin() {
  Wire.beginTransmission(ADDR);
  present = Wire.endTransmission() == 0;
  Serial.printf("RTC: PCF8563 %s at 0x%02X\n",
                present ? "found" : "NOT found", ADDR);
  return present;
}

bool read(time_t &utc) {
  if (!present)
    return false;
  Wire.beginTransmission(ADDR);
  Wire.write(REG_SECONDS);
  if (Wire.endTransmission(false) != 0)
    return false;
  uint8_t r[7];
  if (Wire.requestFrom(ADDR, (uint8_t)sizeof(r)) != sizeof(r))
    return false;
  for (auto &b : r)
    b = Wire.read();

  if (r[0] & VL_BIT)
    return false; // lost power without a coin cell -- not trustworthy
  int sec = fromBcd(r[0] & 0x7F);
  int min = fromBcd(r[1] & 0x7F);
  int hour = fromBcd(r[2] & 0x3F);
  int day = fromBcd(r[3] & 0x3F);
  int month = fromBcd(r[5] & 0x1F);
  int year = 2000 + fromBcd(r[6]); // century bit ignored: 2000-2099
  if (sec > 59 || min > 59 || hour > 23 || day < 1 || day > 31 ||
      month < 1 || month > 12 || year < 2024)
    return false;
  utc = utcFromFields(year, month, day, hour, min, sec);
  return true;
}

bool write(time_t utc) {
  if (!present)
    return false;
  struct tm t;
  gmtime_r(&utc, &t);
  Wire.beginTransmission(ADDR);
  Wire.write(REG_CONTROL_1);
  Wire.write(0x00); // control_status_1: STOP clear (running), normal mode
  if (Wire.endTransmission() != 0)
    return false;

  Wire.beginTransmission(ADDR);
  Wire.write(REG_SECONDS);
  Wire.write(toBcd(t.tm_sec)); // VL bit written as 0 -- clears it
  Wire.write(toBcd(t.tm_min));
  Wire.write(toBcd(t.tm_hour));
  Wire.write(toBcd(t.tm_mday));
  Wire.write(toBcd(t.tm_wday));
  Wire.write(toBcd(t.tm_mon + 1));
  Wire.write(toBcd(t.tm_year % 100));
  return Wire.endTransmission() == 0;
}

} // namespace rtc_clock
