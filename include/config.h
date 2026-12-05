// Dashboard configuration. Not secret -- committed as-is.
// Credentials and API keys go in secrets.h (see secrets.example.h).
//
// LATITUDE/LONGITUDE/REFRESH_MINUTES/SCREEN_OFF_*/TIMEZONE_POSIX/
// INCLUDE_HOLIDAYS/HOLIDAYS_URL/SHOW_EMPTY_DAYS/DEMO_EVENTS below are just the
// first-boot defaults, same as WEATHERAPI_KEY/ICAL_URL in secrets.h:
// settings::latitude() etc. (settings.h) check NVS first and fall back
// to these compile-time values only if nothing's been saved from the
// settings page (settings_server.h) yet. Reading these constants
// directly (instead of through settings.h) anywhere outside settings.cpp
// would silently ignore anything set from that page.
#pragma once

#include "board.h"

// Panel geometry (native landscape) -- 800x480 on the E1001, 1872x1404
// on the E1003; see board.h.
constexpr int WIDTH = board::PANEL_WIDTH;
constexpr int HEIGHT = board::PANEL_HEIGHT;

// 40/60 split: left column for today + current weather, right column for
// the schedule. Sizes are written in E1001 pixels and scaled by
// board::px() (x1 on the E1001, x7/3 on the E1003).
constexpr int LEFT_WIDTH = board::px(320);
constexpr int DIVIDER_X = LEFT_WIDTH;
constexpr int MARGIN = board::px(16);

// How far ahead to even consider events from the calendar feed -- NOT
// how many get shown; that's purely however many fit in the schedule
// column's vertical space (render.cpp stops drawing once it runs out of
// room, regardless of how many days that spans). 365 days is really
// "effectively no limit for display purposes" rather than a meaningful
// cutoff -- it exists so a near-empty sparse calendar still has a full
// year of candidates to pull the next N events from, instead of coming
// up empty just because nothing happens to fall in the next few days.
// MAX_EVENTS bounds the candidate array itself (and, with the feed
// streamed rather than buffered, how long a scan can take) -- comfortably
// above what the screen can actually fit, so it's never the real limit.
constexpr int SCHEDULE_DAYS_AHEAD = 365;
constexpr int MAX_EVENTS = 20;

// Drop an event from the schedule once it ENDED more than this many
// hours ago (from DTEND/DURATION; an event with neither ends when it
// starts, or at the end of its day if all-day). Applied when the feed
// is fetched, so an event disappears at the first refresh after its
// cutoff -- see the settings page's refresh interval. 0 hides events
// as soon as they end. Real feeds only; demo/sample events are fixed.
constexpr int HIDE_PAST_EVENTS_AFTER_HOURS = 2;

// Location used for the weather forecast (weatherapi.com).
// Sample values are for the Empire State Building -- replace with your own.
constexpr double LATITUDE = 40.748441;
constexpr double LONGITUDE = -73.985664;

// How often to redraw, in minutes. The panel's full refresh takes several
// seconds, so don't go much below 15-30 minutes.
constexpr int REFRESH_MINUTES = 30;

// Blank the display overnight. Local time, 0-23; the window may cross
// midnight. Checked on the same REFRESH_MINUTES cadence as the normal
// redraw (see main.cpp's scheduledTick()), so the screen can blank up to
// REFRESH_MINUTES late. KEY0/KEY1
// (see main.cpp) force it off/on immediately regardless of this window.
constexpr bool SCREEN_OFF_ENABLED = true;
constexpr int SCREEN_OFF_START_HOUR = 22; // 10 PM
constexpr int SCREEN_OFF_END_HOUR = 5;    // 5 AM

// Between refreshes the device deep-sleeps (WiFi off, settings page
// unreachable) to last days-to-weeks on battery instead of ~1-2. Pressing
// KEY0 -- or a fresh power-on -- refreshes and then stays awake this long
// with the settings page up before sleeping again; each further KEY0
// press restarts the countdown.
constexpr unsigned long SETTINGS_WINDOW_MINUTES = 5;

// How long the captive portal (provisioning.h) stays up waiting to be
// configured before the device gives up and deep-sleeps -- otherwise a
// power-on with no reachable network (a router outage, or nobody around
// to do setup) keeps it fully awake until the battery dies. While
// paused it quietly retries the saved network every refresh interval
// (so an outage clears itself), and KEY0 reopens the portal. Someone
// actually connected to the setup network holds the timeout off.
constexpr unsigned long SETUP_PORTAL_TIMEOUT_MINUTES = 15;

// If WiFi stays unreachable for this long *during normal operation*
// (not at boot -- see provisioning.h's comment on why boot is already
// covered), restart into the captive portal automatically. Tracked
// across deep-sleep wakes with the system clock (which keeps running
// through deep sleep, NTP-synced or not), but not across a power cycle --
// it doesn't need to: restarting while disconnected already triggers
// the portal on its own (WiFiManager's autoConnect() falls back to it
// when the saved network fails to connect), so manually power-cycling
// via the on/off switch is *also* already "a good way to force AP
// configuration" with zero extra code, for exactly the cases this timer
// exists to handle automatically when nobody's there to do that.
// 360 (6 hours): long enough that a router reboot, an ISP outage, or
// an overnight blip resolves itself first, rather than forcing an
// unnecessary restart+reconfigure for something that would've fixed
// itself. Not exposed on the settings page (unlike the values above) --
// it's a recovery safety net, not something to tune per-deployment the
// way location/refresh-interval/quiet-hours are.
constexpr unsigned long WIFI_FAILURE_RESTART_MINUTES = 360;

// NTP, for the day-of-week/date header. The board's PCF8563 RTC
// (rtc_clock.h) carries the time between syncs, and across power-off
// only once its CR1220 coin cell is fitted.
// TIMEZONE_POSIX is a POSIX TZ rule string, not a fixed offset -- it
// encodes both the UTC offset AND the region's real DST transition
// dates, so DST switches automatically on the correct calendar day
// instead of needing a manual toggle twice a year (which is what this
// project used before: a plain GMT offset + an "observe DST" checkbox
// someone had to flip themselves). Overridable from the settings page
// as a US-city picker -- see settings.h/settings_server.cpp; the
// strings there (and this default) are verified against
// github.com/nayarsystems/posix_tz_db, not invented from memory --
// POSIX TZ sign conventions are easy to get backwards (the offset is
// how much to SUBTRACT from local time to reach UTC, i.e. positive for
// zones *west* of UTC, the opposite of how "UTC-5" reads).
constexpr const char *NTP_SERVER = "pool.ntp.org";
constexpr const char *TIMEZONE_POSIX = "EST5EDT,M3.2.0,M11.1.0"; // US Eastern

// Merge a public holidays feed in alongside ICAL_URL. HOLIDAYS_URL is
// the default feed when the settings page's "Holidays calendar URL"
// field is left empty: Apple's public US holidays (gzip-served and
// built on FREQ=YEARLY rules, both handled -- see calendar_feed.h).
// APPLE_HOLIDAYS_URL/GOOGLE_HOLIDAYS_URL are the two known-good feeds --
// edit them (e.g. Apple's uk_en.ics, Google's en.uk%23holiday...) or
// point HOLIDAYS_URL at GOOGLE_HOLIDAYS_URL to change the default. Any
// iCal feed also works typed straight into the settings page.
constexpr bool INCLUDE_HOLIDAYS = true;
constexpr const char *APPLE_HOLIDAYS_URL =
    "https://calendars.icloud.com/holidays/us_en.ics";
constexpr const char *GOOGLE_HOLIDAYS_URL =
    "webcal://calendar.google.com/calendar/ical/"
    "en.usa%23holiday%40group.v.calendar.google.com/public/basic.ics";
constexpr const char *HOLIDAYS_URL = APPLE_HOLIDAYS_URL;

// List every day in the schedule column, not just days that have
// events -- a day with nothing on it gets a "No events on the schedule."
// row under its header. Off: only days with events are shown (and a
// fully empty calendar shows "Nothing scheduled.").
constexpr bool SHOW_EMPTY_DAYS = false;

// Show a fixed demo set of events (calendar_feed::demoEvents()) instead
// of the iCal and holidays feeds -- for showing someone what the
// schedule looks like without putting a personal calendar on screen.
// No holidays, and one day deliberately left empty; empty days are
// always listed while this is on, so that day shows up.
constexpr bool DEMO_EVENTS = false;
