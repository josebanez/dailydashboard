// Weather & schedule dashboard for the reTerminal E1001 (ESP32-S3, 7.5"
// 800x480 4-level grayscale ePaper) and E1003 (10.3" 1872x1404, 16-level
// grayscale) -- see include/board.h for what differs between them.
//
// Features: the today header (+ indoor temp/humidity when the
// sensor read succeeds), current conditions + outlook from
// weatherapi.com, the schedule side, quiet-hours screen blanking
// (SCREEN_OFF_* in config.h) with manual overrides -- KEY0 (tap) wakes
// now, KEY1 (held 3s) forces it off now -- see scheduledTick() and
// loop() below -- WiFi captive-portal provisioning (see provisioning.h)
// with KEY2 (held 10s) as a manual "forget it, start over" and an
// automatic restart-into-setup-portal after WIFI_FAILURE_RESTART_MINUTES
// of being unreachable mid-operation (see ensureWiFi()), a buzzer chirp
// on every button action/hold-start for feedback that doesn't need
// looking at the device, and a settings page reachable at the device's
// IP (shown at the bottom of the schedule column; see settings_server.h)
// for changing the weatherapi.com key and calendar URL without
// reflashing.
//
// Power: the device deep-sleeps between refreshes (WiFi off, microamps
// instead of tens of mA) -- see goToSleep(). Each refresh is a wake from
// scratch through setup(); any button wakes it early, and KEY0 also
// keeps it awake for SETTINGS_WINDOW_MINUTES so the settings page is
// reachable. Quiet hours sleep straight through to their end.
//
// Setup: copy include/secrets.example.h to include/secrets.h. Those
// values are just the first-boot defaults now, not the only way to set
// them: WIFI_SSID/WIFI_PASSWORD can be left as the placeholder to
// configure WiFi from the captive portal instead (provisioning.h), and
// WEATHERAPI_KEY/ICAL_URL can be changed later from the settings page
// (settings_server.h) -- both take priority over secrets.h once set.

#include <Arduino.h>
#include <SPI.h>
#include <SensirionI2cSht4x.h>
#include <TFT_eSPI.h>
#include <WiFi.h>
#include <Wire.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>
#include <esp_sntp.h>
#include <time.h>

#include "calendar_feed.h"
#include "board.h"
#include "config.h"
#include "provisioning.h"
#include "render.h"
#include "rtc_clock.h"
#include "secrets.h"
#include "settings.h"
#include "settings_server.h"
#include "weather.h"

namespace {

constexpr int BUTTON_KEY0 = 3;
constexpr int BUTTON_KEY1 = 4;
constexpr int BUTTON_KEY2 = 5;
// KEY0 wakes now (redraw); KEY1, held for SLEEP_NOW_HOLD_MS, forces
// quiet hours on now (blanks the screen); KEY2, held for
// FORGET_WIFI_HOLD_MS, forgets the saved WiFi network and restarts
// straight into the setup portal. KEY1/KEY2 are holds rather than taps
// specifically because, unlike KEY0, neither is undone by pressing it
// again -- a hold is a deliberate hurdle against a single accidental
// press doing something a quick re-tap can't fix (KEY1 got the same
// treatment as KEY2 for that reason, at a shorter 3s since blanking
// the screen is far less disruptive than forgetting WiFi). Named
// aliases so the mapping reads at the call site instead of needing
// this comment re-read every time.
constexpr int BUTTON_WAKE_NOW = BUTTON_KEY0;
constexpr int BUTTON_SLEEP_NOW = BUTTON_KEY1;
constexpr int BUTTON_FORGET_WIFI = BUTTON_KEY2;
constexpr unsigned long SLEEP_NOW_HOLD_MS = 3000;
constexpr unsigned long FORGET_WIFI_HOLD_MS = 10000;

// Battery voltage sense, per Seeed's E1001 peripherals cookbook
// (wiki.seeedstudio.com/reterminal_e10xx_with_arduino_peripherals): the
// divider is only powered while ENABLE is HIGH (kept LOW otherwise so it
// isn't a constant drain), and halves the voltage into the ADC.
constexpr int BATTERY_ADC_PIN = 1;
// GPIO21 on the E1001, GPIO40 on the E1003 -- see board.h.
constexpr int BATTERY_ENABLE_PIN = board::BATTERY_ENABLE_PIN;

constexpr int SENSOR_SDA = 19;
constexpr int SENSOR_SCL = 20;
constexpr uint8_t SHT4X_ADDR = 0x44; // SHT40_I2C_ADDR_44, from the Sensirion lib

// Inverted logic (LOW = on), per README.md's hardware reference table --
// used here only as feedback while KEY2 is being held (see loop()).
constexpr int LED_PIN = board::LED_PIN; // GPIO6 E1001, GPIO16 E1003
constexpr int LED_ON = LOW;
constexpr int LED_OFF = HIGH;

// Buzzer feedback for every button action below -- deliberately audible
// rather than (just) the LED above: a beep works for someone who isn't
// looking at the device when they press a button, which a small LED
// doesn't, matching the accessibility reasoning behind this whole
// project's font/display choices. Three distinct tones so the *kind* of
// event is distinguishable without looking: a short high chirp when an
// action actually happens (wake, or a hold reaching its threshold), a
// shorter/lower one when a hold starts (KEY1/KEY2 only -- "measuring,
// keep holding"), and nothing on early release (silence = canceled).
constexpr int BUZZER_PIN = 45;
void beepAction() { tone(BUZZER_PIN, 1500, 120); }
void beepHoldStart() { tone(BUZZER_PIN, 900, 60); }

#ifdef EPAPER_ENABLE
EPaper epaper;
#endif
SensirionI2cSht4x sht4x;

// The device deep-sleeps between refreshes (see goToSleep()), and every
// wake from that is a fresh boot as far as setup()/loop() are concerned
// -- so anything that has to outlast one wake lives in RTC memory.
// RTC_DATA_ATTR only survives deep sleep; a power-on or ESP.restart()
// re-initializes it, so a cold boot still starts clean.
//
// Tracks whether the panel is currently blanked for quiet hours, so a
// wake that finds itself still inside the window doesn't re-clear (and
// re-flash) a screen that's already blank. Losing it on a cold boot
// just costs one extra clear, which is harmless.
RTC_DATA_ATTR bool screenOff = false;
// When the next scheduledTick() is due (epoch seconds). The ESP32 keeps
// its system clock running through deep sleep, so time() stays
// comparable across wakes even before NTP has ever synced.
RTC_DATA_ATTR time_t nextTickAt = 0;

// Deep-sleep timer correction. The wake timer runs off the ESP32's
// internal RC oscillator, which measured ~1% fast (a 2-hour sleep woke
// ~60 s early); the PCF8563 (rtc_clock.h) is crystal-accurate but can't
// wake the chip itself. So each timer wake measures, by the PCF8563, how
// long the last sleep really took versus what the timer was set to, and
// the next sleep's timer is scaled by that ratio. 1.0 until measured;
// relearned after any cold boot (RTC_DATA_ATTR resets then).
RTC_DATA_ATTR double sleepTimerScale = 1.0; // true s per programmed s
RTC_DATA_ATTR time_t sleepStartedAt = 0;
RTC_DATA_ATTR long sleepProgrammedSeconds = 0;

// True only after a cold boot whose WiFi didn't connect, while the
// captive portal waits to be configured -- the device stays awake for
// this, up to SETUP_PORTAL_TIMEOUT_MINUTES (see loop()).
bool portalRunning = false;
unsigned long portalStartedAt = 0;

// Set when that portal timed out: the panel shows "setup paused", timer
// wakes only retry the saved network (no redraw unless it connects), and
// KEY0 restarts into the portal. RTC memory, so it lasts across deep
// sleep but a restart (KEY0's way out) clears it.
RTC_DATA_ATTR bool setupPaused = false;

// millis() deadline before loop() may deep-sleep. 0 (the default, e.g.
// on a timer wake) means "as soon as there's nothing else to do".
unsigned long awakeUntil = 0;

bool settingsServerStarted = false;
void startSettingsServerOnce() {
  if (settingsServerStarted)
    return;
  settings_server::begin();
  settingsServerStarted = true;
}

// After a KEY0 press or a cold boot: stay up long enough for someone to
// actually open the settings page shown on the panel.
void openSettingsWindow() {
  if (WiFi.status() != WL_CONNECTED)
    return; // nothing to serve -- just go back to sleep
  startSettingsServerOnce();
  awakeUntil = millis() + SETTINGS_WINDOW_MINUTES * 60UL * 1000UL;
  Serial.printf("Settings page at http://%s/ for the next %lu minutes.\n",
                WiFi.localIP().toString().c_str(), SETTINGS_WINDOW_MINUTES);
}

// WiFi is off during deep sleep, so every wake that needs the network
// connects from scratch here (provisioning::reconnect() -- the saved/
// secrets.h credentials, never the portal: an unattended wake during a
// router reboot shouldn't open a setup network nobody's looking at).
// Failures are tracked across wakes with time() rather than millis()
// (which restarts at 0 every wake); the system clock keeps running
// through deep sleep, NTP or not. A cold boot resets the tracking, which
// is fine -- see provisioning.h: restarting while disconnected already
// forces the setup portal on its own.
RTC_DATA_ATTR bool wifiFailing = false;
RTC_DATA_ATTR time_t wifiFailSince = 0;

void ensureWiFi() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("Connecting to WiFi...");
    provisioning::reconnect(15000);
  }
  if (WiFi.status() == WL_CONNECTED) {
    wifiFailing = false; // recovered -- reset the clock
    return;
  }

  time_t now = time(nullptr);
  if (!wifiFailing) {
    wifiFailing = true;
    wifiFailSince = now;
    return;
  }
  unsigned long failedMinutes = (unsigned long)(now - wifiFailSince) / 60UL;
  if (failedMinutes >= WIFI_FAILURE_RESTART_MINUTES) {
    // Plain restart, deliberately NOT forgetWiFiAndRestart() -- this is
    // an unattended recovery attempt, not someone deciding the saved
    // network is wrong, so it's worth retrying those same credentials
    // once more on the way back up (maybe whatever was wrong resolved
    // itself) before autoConnect() falls back to the portal on its own
    // if they still don't work. forgetWiFiAndRestart() (KEY2) is the
    // "I know it's wrong, skip straight to the portal" version.
    Serial.printf("WiFi unreachable for over %lu minutes -- restarting.\n",
                  WIFI_FAILURE_RESTART_MINUTES);
    Serial.flush();
    delay(100);
    ESP.restart();
  }
}

// configTzTime() just starts the SNTP client; it doesn't block, and once
// started the ESP32 keeps its clock synced in the background without
// needing to be called again. Call this once, right after WiFi first
// connects -- NOT only inside syncTime() below, which is what this
// project's very first hardware test actually hit: scheduledTick()
// calls getLocalTime() to decide whether it's quiet hours *before* ever
// reaching refreshDashboard() (the only place that used to call this),
// so with no earlier configTzTime() call, that first getLocalTime() has
// nothing to read and fails -- forever, since the one path that would
// fix it is the path that never gets reached. Confirmed live on the
// device: "Could not read local time -- skipping this tick." in a loop,
// never drawing anything.
// settings::timezone() (a POSIX TZ rule string, e.g.
// "EST5EDT,M3.2.0,M11.1.0" -- see config.h's TIMEZONE_POSIX comment),
// not a bare offset, so DST switches automatically on the right
// calendar date with zero other code involved -- every mktime()/
// localtime() call elsewhere just works once this is set. Reading it
// via settings::timezone() rather than the raw config.h constant means
// a timezone change from the settings page actually takes effect -- and
// since syncTime() below calls this again on every refresh (not just
// once at boot), it takes effect on the next scheduled refresh with no
// restart needed, same as every other setting on that page.
void startNtp() {
  configTzTime(settings::timezone().c_str(), NTP_SERVER);
}

// Applies the timezone without starting SNTP, for deciding quiet hours
// on a timer wake before (or without) connecting WiFi -- the clock itself
// survived deep sleep, only the TZ environment didn't.
void applyTimezone() {
  setenv("TZ", settings::timezone().c_str(), 1);
  tzset();
}

// Set when this wake started an SNTP sync; goToSleep() waits for it to
// land before powering the radio down.
bool ntpPending = false;

bool syncTime(struct tm &out) {
  if (WiFi.status() == WL_CONNECTED) {
    startNtp(); // restarts SNTP, which kicks off a fresh sync
    ntpPending = true;
  }
  // Deliberately not waiting for that sync here. After deep sleep the
  // clock is already set (just drifted ~1% -- the RTC's slow clock isn't
  // crystal-accurate), so this returns instantly with a time that's at
  // most a minute or so off -- fine for the dashboard. The correction
  // itself is collected in goToSleep(), after the fetches and panel
  // update: this framework's SNTP waits a random 0-5 s
  // (CONFIG_LWIP_SNTP_MAXIMUM_STARTUP_DELAY) before its first request,
  // which blocking here would add straight onto every wake's radio-on
  // time (confirmed on hardware: 5000 ms on one wake, 400 on another).
  // On a cold boot the clock isn't set at all, and this waits for the
  // first sync as before.
  return getLocalTime(&out, 10000);
}

// Collects the sync syncTime() started, so the next sleep is timed (and
// the next wake's clock starts) from corrected time. Usually already done
// by now -- the fetches and panel update take ~9 s.
void finishNtpSync() {
  if (!ntpPending || WiFi.status() != WL_CONNECTED)
    return;
  ntpPending = false;
  unsigned long start = millis();
  bool synced;
  while (!(synced = sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED) &&
         millis() - start < 6000)
    delay(50);
  Serial.printf("Timing: NTP wait before sleep %lu ms\n", millis() - start);
  if (!synced)
    return;

  // Keep the PCF8563 disciplined by NTP. Its drift is seconds per day, so
  // the logged offset should stay near 0 -- a large one means it lost
  // power (no coin cell) or was never set.
  time_t now = time(nullptr), rtcBefore;
  bool hadTime = rtc_clock::read(rtcBefore);
  if (rtc_clock::write(now)) {
    if (hadTime)
      Serial.printf("RTC: updated from NTP (was off by %+lds)\n",
                    (long)(rtcBefore - now));
    else
      Serial.println("RTC: set from NTP");
  }
}

// Sets the system clock from the PCF8563 on every boot: after deep sleep
// that replaces the ESP32's drifted clock with the crystal-accurate one
// before anything (quiet hours, the dashboard's "Last updated") reads it;
// on a cold boot it means the time is known before -- or without -- NTP,
// as long as the RTC kept power (coin cell). Also does the sleep-timer
// measurement described at sleepTimerScale.
void seedClockFromRtc(esp_sleep_wakeup_cause_t cause) {
  if (!rtc_clock::begin())
    return;
  time_t rtcNow;
  if (!rtc_clock::read(rtcNow)) {
    Serial.println("RTC: time not valid (lost power with no coin cell?) -- "
                   "NTP will set it.");
    return;
  }
  time_t espNow = time(nullptr);
  struct timeval tv = {rtcNow, 0};
  settimeofday(&tv, nullptr);
  Serial.printf("RTC: system clock set from RTC (ESP clock was off by "
                "%+lds)\n",
                (long)(espNow - rtcNow));

  if (cause == ESP_SLEEP_WAKEUP_TIMER && sleepProgrammedSeconds >= 60 &&
      sleepStartedAt > 0) {
    double measured =
        (double)(rtcNow - sleepStartedAt) / (double)sleepProgrammedSeconds;
    // Anything outside +/-10% is a bad measurement (clock set mid-sleep,
    // never-synced start time), not real oscillator drift.
    if (measured > 0.9 && measured < 1.1) {
      sleepTimerScale = measured;
      Serial.printf("RTC: last sleep took %lds for a %lds timer -- sleep "
                    "timer scale now %.4f\n",
                    (long)(rtcNow - sleepStartedAt), sleepProgrammedSeconds,
                    sleepTimerScale);
    }
  }
}

// Handles windows that cross midnight (e.g. 22 -> 6).
bool inQuietHours(int hour, int startHour, int endHour) {
  if (startHour == endHour)
    return false;
  if (startHour < endHour)
    return hour >= startHour && hour < endHour;
  return hour >= startHour || hour < endHour; // window crosses midnight
}

void clearDisplay() {
#ifdef EPAPER_ENABLE
  epaper.fillScreen(TFT_WHITE);
  epaper.update();
#endif
}

render::IndoorReading readSensor() {
  render::IndoorReading reading;
  float temperatureC = 0, humidity = 0;
  int16_t err = sht4x.measureHighPrecision(temperatureC, humidity);
  if (err != 0) {
    char msg[64];
    errorToString(err, msg, sizeof(msg));
    Serial.printf("SHT4x read failed: %s\n", msg);
    return reading; // valid stays false
  }
  reading.valid = true;
  reading.tempF = temperatureC * 9.0f / 5.0f + 32.0f;
  reading.humidityPct = humidity;
  Serial.printf("Onboard sensor: %.0f\xC2\xB0""F, %.0f%% RH\n", reading.tempF,
                reading.humidityPct);
  return reading;
}

// Approximate LiPo resting voltage -> charge, rounded to the nearest 25%.
// Each threshold is the midpoint between neighboring levels of a typical
// single-cell curve (100% 4.20V, 75% ~3.95V, 50% ~3.82V, 25% ~3.73V, 0%
// ~3.5V; Seeed's wiki calls ~3.3V "low"). Approximate on purpose -- the
// reading sags a little under WiFi load, and while plugged into USB it
// reads the charger's ~4.2V, so it shows 100% whenever it's charging.
// There's no separate "charging" signal on this board to tell those
// apart.
int batteryPercentFromVolts(float volts) {
  if (volts >= 4.07f) return 100;
  if (volts >= 3.88f) return 75;
  if (volts >= 3.77f) return 50;
  if (volts >= 3.62f) return 25;
  return 0;
}

render::BatteryReading readBattery() {
  render::BatteryReading reading;
  digitalWrite(BATTERY_ENABLE_PIN, HIGH);
  delay(5); // let the divider settle (same as Seeed's example)
  constexpr int samples = 16;
  uint32_t mvSum = 0;
  for (int i = 0; i < samples; i++)
    mvSum += analogReadMilliVolts(BATTERY_ADC_PIN);
  digitalWrite(BATTERY_ENABLE_PIN, LOW);
  float volts = mvSum / (float)samples / 1000.0f * 2.0f; // 2:1 divider
  // Well below any real LiPo's cutoff -- no battery fitted, or a bad
  // read. Hide the indicator rather than show a misleading "0%".
  if (volts < 2.5f) {
    Serial.printf("Battery: %.2f V (implausible -- not shown)\n", volts);
    return reading;
  }
  reading.valid = true;
  reading.percent = batteryPercentFromVolts(volts);
  Serial.printf("Battery: %.2f V (~%d%%)\n", volts, reading.percent);
  return reading;
}

// Read once per boot, in setup() before the display and radio power up:
// both draw enough to sag the voltage.
render::BatteryReading bootBattery;

// Full redraw: sensor + weather + calendar + render + panel update. Used
// for the normal scheduled refresh and for both button overrides -- there's
// no distinction between "scheduled" and "manual" draws. Takes a few seconds (network fetches + the panel's own
// refresh) -- not instant, whichever triggers it.
void refreshDashboard() {
  render::IndoorReading indoor = readSensor();

  // Per-phase timings, since awake time is what the battery pays for.
  unsigned long phaseStart = millis();
  ensureWiFi();
  Serial.printf("Timing: WiFi %lu ms\n", millis() - phaseStart);
  phaseStart = millis();
  struct tm now;
  if (!syncTime(now)) {
    Serial.println("NTP sync failed -- skipping this refresh.");
    return;
  }
  Serial.printf("Timing: NTP %lu ms\n", millis() - phaseStart);

  weather::Forecast forecast;
  calendar_feed::Schedule schedule;
  String deviceIp = "not connected";
  if (WiFi.status() == WL_CONNECTED) {
    deviceIp = WiFi.localIP().toString();
    // settings::* check NVS (settings_server.h) before falling back to
    // config.h/secrets.h -- see settings.h.
    phaseStart = millis();
    forecast = weather::fetch(settings::latitude(), settings::longitude(),
                               settings::weatherApiKey().c_str());
    Serial.printf("Timing: weather %lu ms\n", millis() - phaseStart);
    phaseStart = millis();
    if (!forecast.ok) {
      Serial.println("Weather fetch failed: " + forecast.error);
    }
    String holidaysUrl =
        settings::includeHolidays() ? settings::holidaysUrl() : String();
    schedule = settings::demoEvents()
                   ? calendar_feed::demoEvents(now)
                   : calendar_feed::fetch(settings::icalUrl().c_str(),
                                          holidaysUrl.c_str(), now);
    // calendar_feed::fetch() only logs on failure (same silent-on-success
    // pattern as weather::fetch() above) -- which means a real feed that
    // fetched fine but legitimately has zero events in the next
    // SCHEDULE_DAYS_AHEAD days is indistinguishable, from serial alone,
    // from a fetch that silently failed. This line closes that gap.
    Serial.printf("Timing: calendar %lu ms\n", millis() - phaseStart);
    Serial.printf("Calendar: %d event(s)%s\n", schedule.count,
                  schedule.isDemo     ? " (demo events)"
                  : schedule.isSample ? " (samples -- no real feed, or it "
                                        "didn't work)"
                                      : "");
  } else {
    forecast.ok = false;
    forecast.error = "No WiFi connection";
    schedule = settings::demoEvents()
                   ? calendar_feed::demoEvents(now)
                   : calendar_feed::fetch("", "", now); // no network -- go
                                                        // straight to samples
                                                        // rather than attempt+fail
  }

#ifdef EPAPER_ENABLE
  phaseStart = millis();
  render::drawDashboard(epaper, forecast, schedule,
                         // Demo mode always lists empty days -- showing
                         // one is part of the point (see DEMO_EVENTS).
                         settings::showEmptyDays() || schedule.isDemo, now,
                         indoor, bootBattery,
                         deviceIp.c_str(), settings_server::password());
  epaper.update();
  Serial.printf("Timing: draw + panel update %lu ms\n", millis() - phaseStart);
#else
  Serial.println(
      "EPAPER_ENABLE not defined -- check driver.h / BOARD_SCREEN_COMBO.");
#endif
  screenOff = false;
}

// The periodic quiet-hours check. Runs on the same REFRESH_MINUTES cadence as a normal redraw (see
// config.h's SCREEN_OFF_* comment for what that means for timing) --
// KEY0/KEY1 are what let you act sooner than that.
// Quiet hours end at the next endHour:00 local time -- today if that's
// still ahead, otherwise tomorrow (mktime() normalizes tm_mday + 1 across
// month ends and DST changes).
time_t quietHoursEnd(const struct tm &now, int endHour) {
  struct tm end = now;
  if (now.tm_hour >= endHour)
    end.tm_mday += 1;
  end.tm_hour = endHour;
  end.tm_min = 0;
  end.tm_sec = 0;
  end.tm_isdst = -1;
  return mktime(&end);
}

void scheduledTick() {
  struct tm now;
  // 10s, not a snappy 1s -- the very first call after startNtp() can
  // otherwise lose the race against the first SNTP round-trip and skip
  // the whole tick, which (before the startNtp() fix above) meant
  // waiting the full REFRESH_MINUTES for the next chance. scheduledTick()
  // itself only runs once per REFRESH_MINUTES (or once at boot/reconnect),
  // so blocking here isn't the tight loop it would be anywhere else.
  bool haveTime = getLocalTime(&now, 10000);
  // Only after getLocalTime(): on a cold boot the clock jumps from 1970 to
  // the real date when the first NTP sync lands, which would leave a
  // deadline computed beforehand decades in the past -- confirmed on
  // hardware as an immediate second refresh right after the first.
  nextTickAt = time(nullptr) + settings::refreshMinutes() * 60L;
  if (!haveTime) {
    Serial.println("Could not read local time -- skipping this tick.");
    return;
  }

  int screenOffStart = settings::screenOffStartHour();
  int screenOffEnd = settings::screenOffEndHour();
  if (settings::screenOffEnabled() &&
      inQuietHours(now.tm_hour, screenOffStart, screenOffEnd)) {
    if (screenOff) {
      Serial.println("Quiet hours -- display already blank, skipping.");
    } else {
      Serial.printf("Quiet hours (%02d:00-%02d:00) -- clearing display.\n",
                    screenOffStart, screenOffEnd);
      clearDisplay();
      screenOff = true;
    }
    // Nothing to do until the window ends, so don't wake every
    // REFRESH_MINUTES just to find the screen already blank. If the RTC
    // drifted and this lands a little early, the next wake just sees
    // quiet hours again and sleeps the remaining few minutes.
    nextTickAt = quietHoursEnd(now, screenOffEnd);
    return;
  }

  refreshDashboard();
}

// Timer wake while setup is paused: maybe the saved network is back (a
// router outage at power-on, say). If so, resume normal operation; if
// not, sleep again without touching the "setup paused" screen.
void retryPausedSetup() {
  nextTickAt = time(nullptr) + settings::refreshMinutes() * 60L;
  Serial.println("Setup paused -- retrying the saved WiFi network...");
  if (!provisioning::reconnect(15000)) {
    Serial.println("Still no WiFi -- staying paused (KEY0 restarts setup).");
    return;
  }
  Serial.println("WiFi is back -- resuming normal operation.");
  setupPaused = false;
  startNtp();
  scheduledTick();
}

void restartIntoSetup() {
  Serial.println("KEY0 pressed while setup is paused -- restarting into "
                 "WiFi setup.");
  beepAction();
  Serial.flush();
  delay(200); // let the beep finish
  ESP.restart(); // cold boot: saved network first, then the portal
}

void goToSleep();

void pauseSetup() {
  Serial.printf("No WiFi setup after %lu minutes -- pausing to save "
                "battery.\n",
                SETUP_PORTAL_TIMEOUT_MINUTES);
  portalRunning = false;
  setupPaused = true;
#ifdef EPAPER_ENABLE
  render::drawSetupPaused(epaper);
  epaper.update();
#endif
  nextTickAt = time(nullptr) + settings::refreshMinutes() * 60L;
  goToSleep(); // also shuts down the portal's AP along with the radio
}

void goToSleep() {
  finishNtpSync();
  time_t now = time(nullptr);
  long seconds = nextTickAt > now ? (long)(nextTickAt - now) : 1;
  long programmed = lround(seconds / sleepTimerScale);
  if (programmed < 1)
    programmed = 1;
  sleepStartedAt = now;
  sleepProgrammedSeconds = programmed;
  Serial.printf("Deep sleep for %lds (timer %lds, scale %.4f; KEY0 wakes "
                "now).\n",
                seconds, programmed, sleepTimerScale);
  Serial.flush();

  // Each step only when it applies: disconnect() logs an error when
  // there's no station link (ESP_FAIL with only the setup portal's AP
  // up, ESP_ERR_WIFI_NOT_INIT on wakes that never started WiFi).
  if (WiFi.status() == WL_CONNECTED)
    WiFi.disconnect(true);
  if (WiFi.getMode() != WIFI_OFF)
    WiFi.mode(WIFI_OFF);

  // Deep sleep releases ordinary GPIO outputs; latch these two so the
  // battery divider stays unpowered and the (active-low) LED stays off.
  digitalWrite(BATTERY_ENABLE_PIN, LOW);
  gpio_hold_en((gpio_num_t)BATTERY_ENABLE_PIN);
  digitalWrite(LED_PIN, LED_OFF);
  gpio_hold_en((gpio_num_t)LED_PIN);
#ifdef BOARD_E1003
  // Cut the display's power too; e-paper keeps its image without it.
  for (int pin : {board::PANEL_ENABLE_PIN, board::ITE_ENABLE_PIN}) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, LOW);
    gpio_hold_en((gpio_num_t)pin);
  }
#endif

  // Any button wakes. GPIO 3/4/5 are RTC-capable on the ESP32-S3, which
  // is what lets ext1 watch them; the internal pull-ups need the RTC
  // peripheral domain kept powered through sleep (a few uA) to work.
  uint64_t buttonMask = 0;
  for (int pin : {BUTTON_KEY0, BUTTON_KEY1, BUTTON_KEY2})
    buttonMask |= 1ULL << pin;
  esp_sleep_enable_ext1_wakeup_io(buttonMask, ESP_EXT1_WAKEUP_ANY_LOW);
  esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);
  for (int pin : {BUTTON_KEY0, BUTTON_KEY1, BUTTON_KEY2}) {
    rtc_gpio_pullup_en((gpio_num_t)pin);
    rtc_gpio_pulldown_dis((gpio_num_t)pin);
  }

  esp_sleep_enable_timer_wakeup((uint64_t)programmed * 1000000ULL);
  esp_deep_sleep_start(); // does not return -- next wake starts at setup()
}

} // namespace

void setup() {
  // Which of three kinds of boot this is: a timer wake (scheduled
  // refresh), a button wake (ext1 -- status says which key), or a cold
  // boot (power-on, reset, ESP.restart()), which does the full
  // provisioning flow below.
  esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  bool fromSleep =
      cause == ESP_SLEEP_WAKEUP_TIMER || cause == ESP_SLEEP_WAKEUP_EXT1;
  int wakeButton = -1;
  if (cause == ESP_SLEEP_WAKEUP_EXT1) {
    uint64_t status = esp_sleep_get_ext1_wakeup_status();
    if (status)
      wakeButton = __builtin_ctzll(status);
  }

  // Undo goToSleep()'s pin setup before reconfiguring these pins.
  gpio_hold_dis((gpio_num_t)BATTERY_ENABLE_PIN);
  gpio_hold_dis((gpio_num_t)LED_PIN);
#ifdef BOARD_E1003
  gpio_hold_dis((gpio_num_t)board::PANEL_ENABLE_PIN);
  gpio_hold_dis((gpio_num_t)board::ITE_ENABLE_PIN);
#endif
  for (int pin : {BUTTON_KEY0, BUTTON_KEY1, BUTTON_KEY2})
    rtc_gpio_deinit((gpio_num_t)pin);

  Serial.begin(115200);
  delay(200);
  Serial.printf("%s dashboard starting (%s)...\n", board::NAME,
                cause == ESP_SLEEP_WAKEUP_TIMER  ? "timer wake"
                : cause == ESP_SLEEP_WAKEUP_EXT1 ? "button wake"
                                                 : "cold boot");

  pinMode(BUTTON_KEY0, INPUT_PULLUP);
  pinMode(BUTTON_KEY1, INPUT_PULLUP);
  pinMode(BUTTON_KEY2, INPUT_PULLUP);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LED_OFF);

  pinMode(BATTERY_ENABLE_PIN, OUTPUT);
  digitalWrite(BATTERY_ENABLE_PIN, LOW);
  // No analogReadResolution()/analogSetPinAttenuation() calls, unlike
  // Seeed's example: 12-bit / 11 dB are already this core's defaults, and
  // on real hardware the per-pin call just logs "Pin is not configured
  // as analog channel" (the pin isn't registered as analog until its
  // first read), while the global analogSetAttenuation() was followed by
  // NTP failing on every boot (3/3; 0 failures without it) -- cause not
  // pinned down, but neither call is needed.

  bootBattery = readBattery();

  Wire.begin(SENSOR_SDA, SENSOR_SCL);
  sht4x.begin(Wire, SHT4X_ADDR);
  seedClockFromRtc(cause); // same I2C bus as the SHT4x

  settings::begin();
  applyTimezone();

#ifdef EPAPER_ENABLE
#ifdef BOARD_E1003
  // Give the display's supply time to come back up after deep sleep:
  // epaper.begin() resets the controller almost as soon as it enables it.
  for (int pin : {board::PANEL_ENABLE_PIN, board::ITE_ENABLE_PIN}) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, HIGH);
  }
  delay(100);
#endif
  epaper.begin();
  // The white clear is a cold-boot-only reset of whatever the panel was
  // left showing. A wake from deep sleep is just "redraw", and clearing
  // first would flash the panel twice (and spend twice the energy) on
  // every single refresh.
  if (!fromSleep) {
    epaper.fillScreen(TFT_WHITE);
    epaper.update();
  }
  epaper.initGrayMode(board::GRAY_LEVELS);
#else
  Serial.println(
      "EPAPER_ENABLE not defined -- check driver.h / BOARD_SCREEN_COMBO.");
#endif

  if (fromSleep) {
    if (setupPaused && wakeButton == BUTTON_WAKE_NOW) {
      restartIntoSetup(); // does not return
    } else if (setupPaused && wakeButton < 0) {
      retryPausedSetup();
    } else if (wakeButton == BUTTON_WAKE_NOW) {
      Serial.println("KEY0 pressed -- waking now (refreshing display).");
      beepAction();
      refreshDashboard();
      openSettingsWindow();
    } else if (wakeButton >= 0) {
      // KEY1/KEY2: loop()'s hold handling takes it from here, and it
      // doesn't sleep while a key is still down. The short grace just
      // covers the gap until loop() first reads the pin.
      awakeUntil = millis() + 500;
    } else {
      // Timer: no WiFi needed if this turns out to be quiet hours.
      scheduledTick();
    }
    return;
  }

#ifdef EPAPER_ENABLE
  bool connected = provisioning::begin(epaper);
#else
  // No display to show the portal's AP info on, so there's no point
  // starting it -- just try secrets.h directly as a last resort.
  bool connected = provisioning::reconnect(15000);
#endif
  if (connected) {
    startNtp(); // must happen before the first scheduledTick() -- see
                // startNtp()'s comment
    // Applies the quiet-hours check immediately too -- booting
    // during the quiet window shows a blank screen rather than the
    // dashboard, by design. Press KEY0 to override.
    scheduledTick();
    openSettingsWindow();
  } else {
    portalRunning = true;
    portalStartedAt = millis();
    Serial.printf("Waiting for WiFi setup via the captive portal (up to %lu "
                  "minutes)...\n",
                  SETUP_PORTAL_TIMEOUT_MINUTES);
  }
}

void loop() {
  if (portalRunning) {
    provisioning::process();
    if (WiFi.status() != WL_CONNECTED) {
      // Someone joined the setup network -- don't pull it out from under
      // them mid-form; the timeout restarts once they leave.
      if (WiFi.softAPgetStationNum() > 0)
        portalStartedAt = millis();
      else if (millis() - portalStartedAt >=
               SETUP_PORTAL_TIMEOUT_MINUTES * 60UL * 1000UL)
        pauseSetup(); // does not return
      return; // stays awake until setup's done (or the timeout above)
    }
    portalRunning = false;
    Serial.println("WiFi connected -- showing dashboard.");
    startNtp(); // must happen before the first scheduledTick() -- see
                // startNtp()'s comment
    scheduledTick();
    openSettingsWindow();
  }

  if (settingsServerStarted)
    settings_server::handleClient(); // cheap no-op between requests

  // KEY0 acts immediately (a tap), but the next scheduledTick() (up to
  // REFRESH_MINUTES later) re-applies whatever the clock says: a manual
  // wake inside the quiet-hours window gets blanked away again at the
  // next tick. That's deliberate -- it's a "do it now" override of the
  // schedule, not a separate always-remembered state, so behavior stays
  // predictable instead of needing its own override-tracking state
  // machine. If that's surprising in practice, the fix is a "manual
  // until the window changes" flag here. (Pressed while asleep, KEY0
  // wakes the device and setup() does the same thing.)
  if (digitalRead(BUTTON_WAKE_NOW) == LOW) {
    if (setupPaused)
      restartIntoSetup(); // does not return
    Serial.println("KEY0 pressed -- waking now (refreshing display).");
    beepAction();
    refreshDashboard();
    openSettingsWindow(); // restarts the countdown
    delay(200); // crude debounce
  }

  // KEY1/KEY2 both use the same hold pattern: tracked across loop()
  // iterations (not a blocking delay()) so releasing early aborts
  // instantly and nothing else -- the settings page, the other
  // buttons, scheduledTick() -- stalls for the full hold duration on
  // every tap. LED_PIN lights and a low beep sounds the moment either
  // is first pressed (so it's clear the hold registered at all), and a
  // higher "action" beep marks the hold actually completing; releasing
  // early is silent (silence = canceled). Pressed while asleep, either
  // key wakes the device and the hold is measured from here.
  // HOLD_DONE marks a completed KEY1 hold whose key is still down, so it
  // doesn't immediately start counting a second hold.
  constexpr unsigned long HOLD_DONE = ~0UL;
  static unsigned long sleepNowPressStart = 0;
  if (digitalRead(BUTTON_SLEEP_NOW) == LOW) {
    if (sleepNowPressStart == 0) {
      sleepNowPressStart = millis();
      Serial.printf("KEY1 held -- keep holding for %lus to clear the "
                    "display...\n",
                    SLEEP_NOW_HOLD_MS / 1000);
      digitalWrite(LED_PIN, LED_ON);
      beepHoldStart();
    } else if (sleepNowPressStart != HOLD_DONE &&
               millis() - sleepNowPressStart >= SLEEP_NOW_HOLD_MS) {
      Serial.println("KEY1 held long enough -- quiet hours now (clearing "
                      "display).");
      beepAction();
      digitalWrite(LED_PIN, LED_OFF);
      clearDisplay();
      screenOff = true;
      sleepNowPressStart = HOLD_DONE;
    }
  } else if (sleepNowPressStart != 0) {
    if (sleepNowPressStart != HOLD_DONE) {
      Serial.println("KEY1 released early -- clear canceled.");
      digitalWrite(LED_PIN, LED_OFF);
    }
    sleepNowPressStart = 0;
  }

  static unsigned long forgetWifiPressStart = 0;
  if (digitalRead(BUTTON_FORGET_WIFI) == LOW) {
    if (forgetWifiPressStart == 0) {
      forgetWifiPressStart = millis();
      Serial.printf("KEY2 held -- keep holding for %lus to forget WiFi and "
                    "restart into setup portal...\n",
                    FORGET_WIFI_HOLD_MS / 1000);
      digitalWrite(LED_PIN, LED_ON);
      beepHoldStart();
    } else if (millis() - forgetWifiPressStart >= FORGET_WIFI_HOLD_MS) {
      Serial.println("KEY2 held long enough -- forgetting WiFi, restarting "
                      "into setup portal.");
      beepAction();
      provisioning::forgetWiFiAndRestart(); // does not return
    }
  } else if (forgetWifiPressStart != 0) {
    Serial.println("KEY2 released early -- WiFi forget canceled.");
    digitalWrite(LED_PIN, LED_OFF);
    forgetWifiPressStart = 0;
  }

  // Only reachable while staying awake (settings window, a long hold):
  // don't let a due refresh wait for the next wake.
  if (time(nullptr) >= nextTickAt) {
    if (setupPaused)
      retryPausedSetup();
    else
      scheduledTick();
  }

  // Never sleep with a key down: ext1 would wake again instantly, and a
  // KEY1/KEY2 hold in progress needs to keep being measured.
  bool anyKeyDown = digitalRead(BUTTON_KEY0) == LOW ||
                    digitalRead(BUTTON_KEY1) == LOW ||
                    digitalRead(BUTTON_KEY2) == LOW;
  if (!anyKeyDown && (long)(millis() - awakeUntil) >= 0)
    goToSleep();

  delay(10); // no need to spin flat-out while awake
}
