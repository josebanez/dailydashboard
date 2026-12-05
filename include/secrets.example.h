// Copy this file to secrets.h (same folder) and fill in your own values.
// secrets.h is gitignored, so your WiFi password and API key never get
// checked into the repo -- main.cpp #includes "secrets.h", not this file.
#pragma once

// Optional: leave these as the placeholder to set WiFi up from the
// device's own captive portal instead (see provisioning.h and
// README.md's "WiFi setup" section) -- the portal also handles a
// network that was configured here but no longer connects.
#define WIFI_SSID "your-wifi-name"
#define WIFI_PASSWORD "your-wifi-password"

// Get a free key at https://www.weatherapi.com/
#define WEATHERAPI_KEY "your-weatherapi.com-key"

// Secret iCal feed URL (e.g. Google Calendar's "Secret address in iCal
// format" from the calendar's settings page). Leave empty/unset to show
// sample events instead -- see calendar_feed.h.
#define ICAL_URL ""

// Password for the WiFi setup AP ("reTerminal-Setup") -- doesn't need to
// be strong, just needs to be 8+ characters (ESP32 soft-AP/WPA2's
// minimum; shorter is rejected). Leave empty to get a random 8-letter
// one generated fresh each time the portal opens and shown on the
// status screen -- see provisioning.h.
#define SETUP_AP_PASSWORD ""
