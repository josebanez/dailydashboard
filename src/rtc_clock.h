// The board's PCF8563 real-time clock (I2C 0x51, same SDA 19 / SCL 20 bus
// as the SHT4x), per Seeed's E-series RTC cookbook
// (wiki.seeedstudio.com/reterminal_e10xx_with_arduino_peripherals_2).
//
// Why use it at all when NTP is there: it runs off a 32.768 kHz crystal
// (seconds per day), while the ESP32-S3's own deep-sleep clock is an
// internal RC oscillator that measured ~1% fast on this device (about a
// minute per 2-hour sleep). main.cpp reads it on every boot to set the
// system clock, writes NTP's time back into it after each sync, and uses
// it to measure (and correct) how far off each deep sleep actually ran.
//
// What it can't do: its INT pin isn't wired to the ESP32, so it can't
// wake the device itself -- the wake timer is still the ESP32's.
//
// Stored as UTC, so DST/timezone changes never touch it. Keeps time
// through deep sleep on the main battery; across a power-off only with
// the CR1220 coin cell fitted (back panel, not pre-installed). Without
// one, the chip's VL ("voltage low") flag is set after power loss and
// read() refuses the time until the next NTP sync rewrites it.
#pragma once

#include <time.h>

namespace rtc_clock {

// Probes the chip. Call after Wire.begin(). Logs what it found.
bool begin();

// Fills `utc` and returns true only if the chip answered and its time is
// trustworthy (VL clear, fields in range).
bool read(time_t &utc);

// Sets the chip's time (and clears VL). Returns false on an I2C error.
bool write(time_t utc);

} // namespace rtc_clock
