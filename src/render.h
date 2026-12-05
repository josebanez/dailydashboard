// Compose the dashboard: today + current weather on the left (320px),
// schedule on the right (480px).
#pragma once

#include <TFT_eSPI.h>
#include <time.h>

#include "calendar_feed.h"
#include "weather.h"

namespace render {

struct IndoorReading {
  bool valid = false;
  float tempF = 0;
  float humidityPct = 0;
};

// Battery charge, rounded to the nearest 25% (0/25/50/75/100) -- coarse
// on purpose: it's only meant to say "plug it in soon", and voltage-based
// estimates on a LiPo aren't trustworthy at finer resolution anyway (see
// main.cpp's readBattery()). valid=false hides the indicator entirely.
struct BatteryReading {
  bool valid = false;
  int percent = 0;
};

// now: local time (already NTP-synced; see main.cpp). deviceIp: just the
// bare IP (e.g. "192.168.1.42") -- shown at the bottom of the schedule
// column with webPassword, the settings page's login (see
// settings_server.h). battery is drawn next to them. showEmptyDays: list days with no
// events too, as "No events on the schedule." (settings::showEmptyDays()).
void drawDashboard(TFT_eSPI &gfx, const weather::Forecast &forecast,
                    const calendar_feed::Schedule &schedule,
                    bool showEmptyDays, const struct tm &now,
                    const IndoorReading &indoor,
                    const BatteryReading &battery, const char *deviceIp,
                    const char *webPassword);

// Full-screen (not the 320/480 split) status page shown while the WiFi
// captive portal is waiting to be configured -- see provisioning.h.
// apSsid/apPassword: the open setup network's name and password. ip:
// the portal's address (typically "192.168.4.1") for the "if it doesn't
// open automatically" fallback instruction.
void drawProvisioning(TFT_eSPI &gfx, const char *apSsid,
                       const char *apPassword, const char *ip);

// Shown briefly after the portal's form is submitted, while WiFiManager
// applies the new credentials and reconnects.
void drawProvisioningSaving(TFT_eSPI &gfx);

// Shown when the portal above times out unconfigured
// (SETUP_PORTAL_TIMEOUT_MINUTES) and the device goes to deep sleep
// instead of running the battery down: the setup network is gone, so
// the provisioning screen's instructions no longer apply.
void drawSetupPaused(TFT_eSPI &gfx);

} // namespace render
