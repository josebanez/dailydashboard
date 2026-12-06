# reTerminal E1001 / E1003 Daily Dashboard

Weather & daily schedule dashboard for the Seeed reTerminal E1001 (ESP32-S3, 7.5" 800×480,
4-level grayscale ePaper) and reTerminal E1003 (10.3" 1872×1404, 16-level
grayscale ePaper). See `tools/README.md` for the font pipeline
and what's deferred.

## Supported models

The same code builds for either model; pick one with PlatformIO's `-e`:

| Model | Build env | Panel |
|---|---|---|
| E1001 | `reterminal_e1001` | 7.5" 800×480, 4 gray levels |
| E1003 | `reterminal_e1003` | 10.3" 1872×1404, 16 gray levels |

Everything that differs lives in `include/board.h`. On the E1003 the
whole layout is the E1001's, scaled up by 7/3 (with fonts generated at
matching sizes -- see `src/fonts.h`), and the extra height goes to more
schedule rows. Two pins also move on the E1003: the user LED (GPIO6 →
GPIO16) and the battery-sense enable (GPIO21 → GPIO40; GPIO21 powers the
E1003's display controller instead). In the instructions below, swap
`reterminal_e1001` for `reterminal_e1003` if you have the 10.3" model.

## Build

```sh
pio run -e reterminal_e1001             # compile (plain `pio run` builds both)
pio run -e reterminal_e1001 -t upload   # flash over USB
pio device monitor                      # serial log (115200 baud)
```

First build downloads Seeed's ESP32-S3 platform package, the Arduino
framework, and Seeed_GFX/ArduinoJson/Sensirion libraries -- expect it to
take a while.

## Flashing from VS Code (PlatformIO IDE)

The CLI above works fine, but if you'd rather not touch a terminal:

1. **Install VS Code**, then open its Extensions view (`Ctrl+Shift+X` /
   `Cmd+Shift+X` on Mac), search for **PlatformIO IDE**, and install it.
   Restart VS Code when it asks. (PlatformIO Core -- the `pio` CLI --
   comes bundled; you don't need to install it separately.)
2. **Open this project as a folder**: `File > Open Folder...` and select
   the `dailydashboard` directory (the one with `platformio.ini` in it) --
   not a single file, and not the parent `repos` folder. Opening the
   right folder is what makes PlatformIO recognize it as a project; a
   new icon (an alien head) appears in the left activity bar once it
   does, and the first open re-triggers the same one-time toolchain/library
   download as the CLI's first build.
3. **Fill in `secrets.h` first** if you haven't -- see "Setup: WiFi +
   weatherapi.com key" below. The project builds fine without it, but
   the firmware won't have working weatherapi.com/calendar access until
   you do (or you use the captive portal / settings page afterward).
4. **Connect the device**: USB-C, direct to the computer (not through
   an unpowered hub, which can undervoltage the upload). The reTerminal
   E1001 uses a CH341/CH34x USB-to-serial chip, not native USB -- driver
   needs depend on your OS:
   - **Windows 11**: driver's included, nothing to do.
   - **Windows 10 or earlier**: install the CH341 driver from
     [WCH's official site](https://www.wch.cn/download/CH341SER_EXE.html).
   - **macOS**: install the CH34x driver from WCH, then enable it under
     *System Settings > Privacy & Security* (macOS blocks new kernel
     extensions until you explicitly allow them there).
   - **Linux**: usually works out of the box (the `ch341` driver is
     in-kernel on most modern distros).

   If the device was asleep or shut down, flashing won't work until you
   wake it first -- Seeed's own docs for this board call this out
   explicitly, so it's not just a generic "did you plug it in" issue.
5. **Build**: click the checkmark (✓) icon in the blue status bar at
   the bottom of the window, or run `PlatformIO: Build` from the
   Command Palette (`Ctrl+Shift+P` / `Cmd+Shift+P`). Equivalent to
   `pio run`.
6. **Upload**: click the right-arrow (→) icon next to the checkmark, or
   `PlatformIO: Upload` from the Command Palette. PlatformIO
   auto-detects the serial port in the overwhelming majority of cases;
   if it uploads to the wrong device or can't find one, open the
   PlatformIO sidebar (the alien head icon) → **PROJECT TASKS** →
   `reterminal_e1001` → **General** → **Upload**, which lets you pick
   the port explicitly, or add `upload_port = /dev/ttyUSB0` (Linux/Mac;
   `COM5`-style on Windows) under `[env:reterminal_e1001]` in
   `platformio.ini` to pin it.
7. **Serial monitor**: click the plug icon to the right of Upload, or
   `PlatformIO: Serial Monitor`. Baud rate is already set via
   `monitor_speed = 115200` in `platformio.ini`, so you shouldn't need
   to configure anything -- you should see `reTerminal E1001 dashboard
   starting...` and the WiFi connection/provisioning log lines described
   throughout this README.

**Linux permission gotcha**: if the port shows up but upload fails with
a permissions error, your user likely isn't in the `dialout` group yet:

```sh
sudo usermod -a -G dialout $USER
```

then log out and back in (group membership changes don't apply to
already-open sessions) -- this is a one-time setup step per machine,
not specific to this project.

## Setup: WiFi + weatherapi.com key

Copy the secrets template and fill in your own values:

```sh
cp include/secrets.example.h include/secrets.h
```

```c
#define WIFI_SSID "your-wifi-name"       // optional now -- see "WiFi setup" below
#define WIFI_PASSWORD "your-wifi-password"
#define WEATHERAPI_KEY "your-weatherapi.com-key"   // free key: weatherapi.com
#define ICAL_URL ""   // e.g. Google Calendar's "Secret address in iCal format";
                      // leave empty for sample events (see calendar_feed.h)
```

`include/secrets.h` is gitignored -- it never gets committed. `src/main.cpp`
`#include`s it directly, so a rebuild after editing it is all that's
needed. These are just the first-boot defaults now, though, not the
only way to set any of the four: `WIFI_SSID`/`WIFI_PASSWORD` can be left
as the placeholder and set up from the device's captive portal instead
(next section), and `WEATHERAPI_KEY`/`ICAL_URL` can be changed later
from the settings page ("Settings page" below) without
reflashing at all.

## WiFi setup (captive portal)

If `WIFI_SSID`/`WIFI_PASSWORD` in `secrets.h` are left as the placeholder
(or just don't connect), the device opens its own password-protected
WiFi network and shows how to join it right on the panel:

> **Wi-Fi Setup Needed**

The 800×480 panel splits into two columns below that title:

- **Left:** "Join this Wi-Fi network: **reTerminal-Setup**", its
  password ("**FXQPLHZT**", for example), and the fallback URL
  (**http://192.168.4.1**) for if a setup page doesn't open
  automatically.
- **Right:** "Or scan to join:" above a QR code of the same network
  (standard `WIFI:T:WPA;S:...;P:...;;` payload) -- most phone camera
  apps recognize it directly and offer a "join network" shortcut, no
  separate scanner app needed. Typing and scanning are just two paths
  to the same network, so neither replaces the other -- scanning won't
  help someone who can't see the screen well enough to aim a camera at
  it, which is exactly who the typed-out text is for.

Joining that network should pop up a "sign in to network" prompt on most
phones/laptops (the usual captive-portal flow); if it doesn't, use the
fallback URL or the QR code. The portal page lets you pick your real
WiFi network and enter its password; submitting it saves the
credentials (in the ESP32's own WiFi NVS storage -- this project doesn't
manage that storage itself) and reconnects. The panel shows "Saving
Wi-Fi Settings... Connecting..." briefly, then the normal dashboard once
connected.

**The portal doesn't wait forever.** If nobody finishes setup within
`SETUP_PORTAL_TIMEOUT_MINUTES` (`config.h`, default 15), the panel
switches to **"Wi-Fi Setup Paused -- press KEY0 to start Wi-Fi setup
again"** and the device deep-sleeps, rather than keeping the radio on
until the battery dies. While paused it quietly retries the saved
network every refresh interval, so a power-on during a router outage
recovers on its own once the router's back; pressing KEY0 restarts the
device into the portal (fresh 15 minutes). The timeout is held off for
as long as a phone/laptop is actually joined to the setup network, so
it won't cut someone off mid-form.

The setup network's password is `SETUP_AP_PASSWORD` from `secrets.h` if
set; otherwise 8 random uppercase letters, regenerated fresh every time
the portal opens and shown on this screen. It doesn't need to be strong
-- it's a one-time local setup step, not something exposed to the
internet -- but ESP32's soft AP requires at least 8 characters for
WPA2 and silently won't start properly below that if you do set your
own.

Implementation: `src/provisioning.cpp`, using
[tzapu/WiFiManager](https://github.com/tzapu/WiFiManager), pinned in
`platformio.ini` to a specific recent commit rather than its last
tagged release (`v2.0.17`, from March 2024) or an unpinned branch --
see that file's comment for why. Connection order on every boot:
`secrets.h` credentials (if set) → whatever credentials a previous
portal session saved → open the portal. See `provisioning.h`'s header
comment for the exact order and reasoning. The QR code on this screen
is generated with vendored code, not a `lib_deps` entry -- see
`tools/README.md`'s "Other vendored code" section for why.

**A build gotcha worth knowing if you touch this file:** Seeed_GFX
builds with `SMOOTH_FONT`, which makes it `#define FS_NO_GLOBALS` before
its own `#include <FS.h>` -- that suppresses the global `using fs::FS;`
alias that `WebServer.h` (pulled in by WiFiManager) needs unqualified.
`provisioning.cpp` works around it by `#include <FS.h>` as its very
first line, before anything pulls in `TFT_eSPI.h` -- see the comment
there for why that ordering fixes it.

### If the network it's configured for stops working

Three ways back into setup mode, for three different situations:

1. **The configured network is unreachable at boot** (wrong password
   now, router replaced, etc.) -- already handled with no extra code:
   WiFiManager's `autoConnect()` falls back to the setup portal itself
   whenever the saved network fails to connect, confirmed directly
   against its source rather than assumed. So **power-cycling the
   device with its on/off switch while it can't reach its network is
   already a working "force setup mode" button** -- nothing needed
   beyond what's already there.
2. **It connects fine, then drops mid-operation and stays down** -- the
   case (1) doesn't cover: wakes from deep sleep deliberately reconnect
   without ever opening the portal, so a router reboot at 3 AM doesn't
   leave a setup network up with nobody looking at it. `ensureWiFi()`
   in `main.cpp` tracks (across wakes) how long it's been
   failing and, past `WIFI_FAILURE_RESTART_MINUTES` (`config.h`, default
   360 -- 6 hours), restarts on its own -- which then falls into case 1's
   already-working path. 6 hours, not something shorter, by default:
   long enough that a transient router reboot or ISP blip resolves
   itself first rather than forcing a restart (and a trip through the
   portal) for something that would've recovered on its own. This
   restart retries the existing saved credentials first (maybe whatever
   broke it is fixed by the time it reconnects) -- it only lands in the
   portal if those still don't work.
3. **You want to force it right now, deliberately** -- hold **KEY2**
   for 10 seconds (the onboard LED lights and a low beep sounds the
   moment the hold starts, then a second beep confirms once it's held
   long enough; releasing early cancels it with no effect -- a deliberate
   hold, not a single press a nudge could trigger by accident). Unlike
   case 2's automatic restart, this erases the saved network first, so
   it skips straight to the portal instead of spending time retrying
   credentials you already know aren't what you want anymore.

## Settings page

Once connected, the device's IP address and the settings-page password
are shown at the bottom of the schedule (right) column, e.g.
`192.168.1.42   Password: KX7MPQ2R`. Browse to `http://<that IP>/` and
log in with that password (any user name works). The device
deep-sleeps between refreshes (see "Battery life" below), so the page is
only reachable for `SETTINGS_WINDOW_MINUTES` (`config.h`, default 5)
after you **press KEY0** (or power it on). The screen doesn't say this,
so put a label on the device (e.g. "Settings: press KEY0, then open the
address shown at the bottom right"). Each further KEY0 press restarts
that countdown. Open it from any device
on the same WiFi network to change any of the following without
reflashing:

- **weatherapi.com key** and **calendar iCal URL**.
- **Include a holidays calendar** + **Holidays calendar URL** -- when
  the checkbox is on, a public holidays feed is merged in alongside your
  own calendar (fetched and combined independently, so a broken/unset
  calendar URL doesn't block the holidays, and vice versa). Leave the
  URL empty for Apple's US holidays (the default), or paste any iCal
  feed. Both known feeds are defined in `include/config.h` --
  `APPLE_HOLIDAYS_URL` and `GOOGLE_HOLIDAYS_URL` -- and `HOLIDAYS_URL`
  picks which one is the default; edit them there (another country's
  feed, say) and reflash. Apple's feed is always served gzip-compressed
  and defines most holidays (Thanksgiving, Christmas, July 4th, ...) as
  yearly repeating rules; both are handled on-device (see the schedule
  notes below), and it's the lighter of the two to fetch: 6 KB
  compressed vs. Google's 121 KB.
- **Show days with no events** -- lists every day from today on in the
  schedule column, with "No events on the schedule." under any day that
  has nothing on it, instead of skipping straight to the next day with
  events. Off by default (`SHOW_EMPTY_DAYS`, `config.h`).
- **Location** (latitude/longitude), **refresh interval**, and **quiet
  hours** (blank the screen overnight).
- **Time zone** -- a dropdown of one city per US time zone (Eastern/
  Central/Mountain/Pacific/Alaska/Hawaii), replacing what used to be a
  raw UTC-offset number plus an "observe DST" checkbox. Each city maps
  to a real POSIX TZ rule string (e.g. `EST5EDT,M3.2.0,M11.1.0`), so
  daylight saving switches automatically on the correct calendar date
  -- no more flipping a checkbox by hand twice a year.

Saved values are stored in the ESP32's NVS flash (via the `Preferences`
library) and take priority over `secrets.h`'s/`config.h`'s compile-time
values from then on; clearing a field back to empty (or, for the
timezone, just leaving it alone) and saving falls back to the compiled-in
default again.

Changes apply on the next scheduled refresh (or press KEY0 for one
immediately).

**The password** is 8 random characters (letters and digits, leaving
out look-alikes such as 0/O and 1/I/L), shown only on the panel, so
using the settings and update pages takes someone who can see the
device. It stays the same while the device sleeps and wakes, and
changes every time the device is powered on or restarts, including
after a firmware update. It's sent over plain HTTP, so someone
watching your network traffic could still capture it. Don't expose this
device's port 80 beyond your LAN (e.g. no port-forwarding it).

Implementation: `src/settings.cpp` (NVS storage) and
`src/settings_server.cpp` (the page itself, `WebServer` on port 80).
Kept as two files on purpose -- `settings_server.h` declares no
`WebServer` types, so including it from `main.cpp` doesn't pull
`WebServer.h` into a translation unit that also has `TFT_eSPI.h` and
re-trigger the `FS_NO_GLOBALS` conflict above.

What's left in `include/config.h` as compile-time-only is layout (panel
dimensions, column widths, margins), the calendar feed's candidate
window/event-array limits, and `WIFI_FAILURE_RESTART_MINUTES` -- edit
and rebuild for those.

## Firmware update over WiFi

New firmware can be installed from a browser instead of over USB, at
`http://<device-ip>/update` -- there's also a link at the bottom of the
settings page. Like the settings page, it's only reachable during the
awake window after a KEY0 press or power-on.

It uses the same login as the settings page: the password shown at
the bottom right of the screen (see "Settings page" above).

1. **Build** with `pio run`, then get the file's SHA-256:
   ```sh
   sha256sum .pio/build/reterminal_e1001/firmware.bin   # macOS: shasum -a 256
   ```
2. **Press KEY0**, open the update page, paste the SHA-256, pick
   `firmware.bin`, and click "Upload and install". The device restarts
   on success, and the screen shows a new password once it redraws.

The device hashes the file as it arrives and refuses to install it
unless the result matches the SHA-256 you pasted, so a corrupted,
truncated, or wrong file is rejected. The current firmware keeps running
in that case. On top of that, the bootloader checks the image's own
built-in checksum before switching to it. This guards against
corruption, not against a malicious file: anyone who can read the
password off the screen can install anything. Signed updates (`UPDATE_SIGN` in the Arduino `Update`
library) would close that gap, but aren't set up.

Implementation: `handleUpdatePage`/`handleUpdateUpload`/`handleUpdateDone`
in `src/settings_server.cpp`. It uses the second app slot already in the
board's default 8 MB partition table (`default_8MB.csv`, about 3.2 MB
per slot), so firmware has to stay under that size.

## Powering off

No shutdown sequence needed -- flip the physical power switch whenever.
Seeed's own docs don't go into the switch's internals (just "slide to
ON"), but nothing in this firmware depends on a clean shutdown to stay
intact:

- **Settings (NVS/`Preferences`)** are written with atomic, CRC-checked
  entries by design -- a power cut mid-write discards just that one
  write on the next boot (reverting to the last good value), not the
  whole settings store. The only real edge case is cutting power in the
  exact instant after clicking "Save" on the settings page; worst case
  there is that one save is lost, not anything corrupted.
- **The ePaper panel** holds its image with zero power -- that's the
  whole point of e-paper. Cutting power mid-refresh can leave a
  partial/garbled image, but that resolves cleanly on the next
  successful refresh; it doesn't damage the panel.
- **No SD card or SPIFFS/LittleFS writes** happen anywhere in this
  firmware (`WebServer.h` pulls those in as a dependency; this project
  never calls into them), so apart from a firmware update (below)
  there's nothing else with a "mid-write" state to worry about during
  normal operation.
- **A firmware update** (see "Firmware update over WiFi") writes to
  the spare app slot and only switches to it once the whole image is
  written and verified. Power lost mid-update leaves the old firmware
  running; just upload again.

**Before switching off for an extended period, hold KEY1 for 3 seconds
first** to blank the screen (see "Quiet hours + button overrides" below
-- same clear it uses overnight). E-paper can show faint ghosting/image
retention from a single static image left on an unpowered panel for a
long stretch; a blank screen has nothing to retain. Worth doing before
a long power-off, not needed for routine day-to-day use.

## Battery life (deep sleep)

Between refreshes the ESP32-S3 is in deep sleep: CPU and WiFi off, the
panel's controller asleep (e-paper keeps its image unpowered; on the
E1003 the display's power enables, GPIO11 and GPIO21, are also held
low). Each
scheduled refresh is a wake that reconnects WiFi, fetches, redraws and
goes straight back to sleep -- about 11 seconds awake out of every
`REFRESH_MINUTES`, versus the always-awake firmware this replaced, which
drew tens of mA around the clock (about a day or two per charge).

- **Any button wakes it immediately.** KEY0 refreshes and keeps the
  settings page up for `SETTINGS_WINDOW_MINUTES`; KEY1/KEY2 holds work as
  before, timed from the press that woke it.
- **Quiet hours sleep through to the end hour** (one wake to blank the
  screen, one to redraw in the morning).
- **Timekeeping uses the board's PCF8563 RTC** (`src/rtc_clock.*`). The
  ESP32's own deep-sleep timer is an internal RC oscillator that
  measured ~1% fast (a 2-hour sleep woke ~60 s early); the PCF8563 runs
  off a 32.768 kHz crystal. Every boot sets the system clock from it,
  every successful NTP sync writes the time back into it, and every
  timer wake measures by it how long the last sleep really took and
  scales the next sleep's timer to match (`sleepTimerScale` in
  `main.cpp`, logged on each sleep). The RTC can't wake the device
  itself -- its INT pin isn't wired to the ESP32 -- hence correcting the
  ESP32's timer rather than replacing it.
- **Without the CR1220 coin cell** (back panel, not pre-installed) the
  RTC keeps time through deep sleep -- the main battery powers it -- but
  loses it at power-off; the chip flags that (VL bit), the firmware
  ignores the RTC until NTP resets it, and a power-on without internet
  can't draw the dashboard. With the coin cell fitted, the time survives
  power-off and a power-on draws immediately, NTP or not.
- **The captive portal is the one fully-awake state**, and it's capped:
  after `SETUP_PORTAL_TIMEOUT_MINUTES` unconfigured it pauses and sleeps
  (see "WiFi setup" above).
- **Measured on hardware** (timer wake, both calendar feeds on): WiFi
  reconnect 1.3 s, NTP 0.4 s, weather 0.9 s, calendars 2.2 s, draw +
  panel refresh 5.8 s -- about 11 s awake per refresh. The serial log
  prints these `Timing:` lines on every refresh. NTP still runs on every
  refresh (the radio's on anyway) to keep the RTC disciplined. It's
  started right after WiFi connects but only waited on just before
  sleeping: this
  framework's SNTP holds its first request for a random 0-5 s
  (`CONFIG_LWIP_SNTP_MAXIMUM_STARTUP_DELAY`), and blocking on it up
  front added that straight onto awake time (measured 5 s on one wake).
  The dashboard is drawn from the RTC-set clock, which is already
  accurate to about a second.
- **Calendar feeds close the connection when done.** `HTTPClient`
  defaults to keep-alive, and the feed parser reads until the server
  closes the socket -- so it used to idle out a 15 s stall timeout per
  feed with the radio on (~33 s of a ~40 s wake with the holidays feed
  on). `calendar_feed.cpp` now requests HTTP/1.0 (`Connection: close`,
  and no chunked encoding whose framing could split an event line) and
  also stops at `END:VCALENDAR`. The `ssl_client ... (-76)` error line
  each feed logs afterward is just the server closing without a TLS
  close_notify -- the feed was already fully read.
- Longer `REFRESH_MINUTES` (settings page) is the biggest remaining
  lever: each wake costs roughly the same regardless of interval.

## Hardware reference (reTerminal E1001)

Confirmed against Seeed's wiki (wiki.seeedstudio.com/reterminal_e10xx_with_arduino*)
and the Seeed_GFX repo -- not guessed:

| Peripheral | Pin(s) | Notes |
|---|---|---|
| ePaper panel | SCK 7, MOSI 9, CS 10, DC 11, RES 12, BUSY 13 | GDEY075T7 panel, UC8179 controller |
| Buttons KEY0/1/2 | GPIO 3 / 4 / 5 | active-low, all three wake from deep sleep; KEY0 wakes now (+ settings page), KEY1 (held 3s) sleeps now, KEY2 (held 10s) forgets WiFi -- see below |
| SHT4x temp/humidity | SDA 19, SCL 20, addr 0x44 | I2C |
| LED | GPIO 6 | inverted (LOW = on) |
| Buzzer | GPIO 45 | |
| Battery sense | ADC GPIO 1, enable GPIO 21 | 2:1 divider; enable HIGH only while sampling |
| RTC (PCF8563) | SDA 19, SCL 20, addr 0x51 | I2C, shared with the SHT4x; CR1220 backup cell (user-fitted); INT not wired to the ESP32 |

## Why Seeed_GFX, not plain GxEPD2

Earlier in this project the display library was GxEPD2 (`Seeed_GxEPD2`,
a fork maintaining Adafruit_GFX compatibility) -- it's well-documented and
the custom Adafruit_GFX font headers in `include/Fonts/` were built
against it. But GxEPD2 on this hardware is strictly 1-bit black/white:
Seeed's docs only expose the panel's 4-level grayscale through a second,
separate library -- **Seeed_GFX**, a TFT_eSPI fork with an `EPaper` class
(`epaper.initGrayMode(GRAY_LEVEL4)`, `TFT_GRAY_0`..`TFT_GRAY_3`). Since
using the grayscale was a stated goal, this project switched to Seeed_GFX.
The font headers carried over unchanged -- TFT_eSPI loads the same GFXfont
struct format via `setFreeFont()`.

## Features

Implemented (see `src/render.cpp`, `src/weather.cpp`, `src/icons.cpp`,
`src/calendar_feed.cpp`):
- Today header ("Today is &lt;Weekday&gt;"), left column, followed by the
  onboard SHT4x's temp/humidity reading on one compact line (e.g. "72°F
  · 48% Inside") -- labeled explicitly as indoor so it doesn't read as
  the outdoor forecast. Shows "Unavailable Inside" instead if the
  sensor read fails. The calendar date moved to the schedule column's
  header ("Schedule for Oct 04, 2026" -- see below) rather than living
  here.
- Current conditions (icon, temp, high/low, description) from
  weatherapi.com.
- Tonight / Tomorrow / Tomorrow Night outlook.
- Weather icons -- procedural TFT_eSPI drawing (no image assets), with
  the accent shapes (sun, rain, lightning) in `TFT_GRAY_1`.
- **Right column / schedule.** Events grouped by day ("Today" /
  "Tomorrow" / weekday), with an 8-event sample
  set shown only if nothing real was configured or
  fetched successfully (`secrets.h`/the settings page -- see below).
  However many upcoming events fit in the column's vertical space get
  shown -- there's no fixed "next N days" cutoff; candidates are pulled
  from up to a year out (`SCHEDULE_DAYS_AHEAD`, `config.h`) so a sparse
  near-term calendar still fills the column from further out instead of
  coming up empty. Optionally includes a public holidays feed merged in
  alongside your own calendar (the settings page's "Include a holidays
  calendar" checkbox + URL). Recurrence support is scoped down from full
  RFC 5545 RRULE: **weekly** repeats (BYDAY,
  INTERVAL, COUNT, UNTIL) and **yearly** repeats -- same date every year
  (birthdays, Christmas) or the nth/last weekday of a month
  (`BYMONTH=11;BYDAY=4TH` for Thanksgiving, `-1MO` for Memorial Day) --
  are expanded; daily/monthly rules and EXDATE cancellations aren't,
  and such a series shows only its first occurrence. gzip-compressed
  feeds are inflated on-device (the ESP32 ROM's miniz). See
  `src/calendar_feed.h` for the exact scope.
- **Footers.** Left column: "Last updated <date/time>". Right column: the device's
  IP, so the settings page (below) can be found without checking the
  router. Next to it, a battery icon with one bar per 25% and a
  label ("75%", or "Low - plug in" at the bottom bucket) -- read from the
  battery-voltage ADC on each refresh and rounded to the nearest 25%,
  just enough to know when to charge it. It's approximate (voltage-based,
  sags a little under WiFi load), and there's no separate charging
  signal on this board, so it reads 100% whenever USB is plugged in. If
  the reading is implausible (under 2.5 V -- no battery fitted, say) the
  icon is left off rather than showing a misleading 0%.

Fonts cover ASCII + Latin-1 Supplement (0x20-0xFF), so accented
characters (é, ñ, ü, etc.) in event titles or elsewhere render
correctly -- verified by round-tripping the ñ/Ñ glyphs out of the
generated headers, not just assumed. See `tools/README.md`.

### Quiet hours + button overrides

`SCREEN_OFF_ENABLED`/`SCREEN_OFF_START_HOUR`/`SCREEN_OFF_END_HOUR` in
`config.h` blank the panel overnight. It's checked on the same `REFRESH_MINUTES` cadence as a normal
redraw -- see `main.cpp`'s `scheduledTick()` -- so the blank can land up
to `REFRESH_MINUTES` after the actual hour. Once blank, the device deep-sleeps straight through to the
end hour instead of waking every `REFRESH_MINUTES` for nothing.

**KEY0 wakes the screen now (a plain tap); KEY1, held for 3 seconds,
forces quiet hours on now (blanks the screen).** Both act immediately
regardless of the schedule, via the same `scheduledTick()` code path's
building blocks. KEY1 is a hold rather than a tap -- same reasoning as
KEY2 below -- so a single accidental brush against it can't blank the
screen; the onboard LED lights and a low beep sounds the moment the
hold starts, a second (higher) beep confirms once it's held the full
3 seconds, and releasing early cancels it with no effect. One nuance
worth knowing rather than being surprised by: these are "do it now"
actions, not a separate always-remembered override state, so the
*next* scheduled check (up to `REFRESH_MINUTES` later) re-applies
whatever the clock says -- a manual KEY0 wake during quiet hours gets
re-blanked again next tick, and a manual KEY1 blank outside quiet hours
gets redrawn away next tick. In practice that reads as "peek at the
dashboard, it goes back to sleep on its own" rather than "disable quiet
hours until I say otherwise" -- if you want the latter, that needs an
extra override-tracking flag that isn't there yet.

KEY2, held 10 seconds (same LED/beep feedback pattern as KEY1, just
longer), forgets the saved WiFi network and restarts into the setup
portal -- see "If the network it's configured for stops working"
above.

WiFi credentials are provisioned via captive portal (see "WiFi setup"
above), and everything else (weatherapi.com key, calendar URL, US
holidays, location, refresh interval, quiet hours, timezone) via the
settings page (see "Settings page" above) -- both now have a
runtime path, not just `secrets.h`/`config.h`.

Not yet implemented -- a separate, nontrivial piece of work, left out rather
than guessed at:
- **Layout and the calendar feed's candidate-window/event-array limits**
  (`config.h`) are still compile-time only -- the settings page covers
  everything that changes per-deployment (location, refresh interval,
  quiet hours, timezone, calendar/holidays), not pixel-level layout.

## License

Copyright (C) 2026 josebanez

This program is free software: you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation, either version 3 of the License, or (at your
option) any later version. See [`LICENSE`](LICENSE) for the full text.

In short: anyone may use, modify, share and even sell this, but any
distributed version -- including firmware flashed onto devices that are
given or sold to others -- must come with its complete source code
under the same license. Nobody can make a closed-source version.

Bundled third-party code and fonts keep their own licenses -- see
[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).
