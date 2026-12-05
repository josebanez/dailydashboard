// Local settings page, up for SETTINGS_WINDOW_MINUTES (config.h) after a
// KEY0 press or a cold boot -- the device deep-sleeps otherwise. Browse
// to the device's IP (shown at the bottom of the schedule column -- see
// render.h's drawDashboard) to
// change the weatherapi.com key, calendar URL, location, refresh
// interval, and quiet hours without reflashing -- see settings.h for
// the full list and the NVS-vs-config.h precedence. This is the "while
// it's on the network" counterpart to
// provisioning.h's captive portal, which only runs before WiFi is
// configured. Deliberately kept header-only-trivial (no WebServer types
// here) so including this from main.cpp doesn't also pull in
// WebServer.h/FS.h into a translation unit that also has TFT_eSPI.h --
// see provisioning.cpp's comment on that conflict.
#pragma once

namespace settings_server {

// Call once, after WiFi connects.
void begin();

// Call every loop() iteration once begin() has been called.
void handleClient();

// Login password for the settings and update pages (any user name).
// Random, shown on the panel next to the IP; changes on every power-on
// or restart, survives deep sleep.
constexpr int PASSWORD_LEN = 8;
const char *password();

} // namespace settings_server
