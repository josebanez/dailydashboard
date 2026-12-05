// Fetch and parse events from an iCal (.ics) feed for the schedule side.
// Scoped down from full RFC 5545:
//
// - FREQ=DAILY, FREQ=WEEKLY and FREQ=YEARLY recurrence are expanded.
//   Weekly honors
//   INTERVAL/COUNT/UNTIL/BYDAY ("every Monday", "every 2 weeks", ...).
//   Daily honors INTERVAL/COUNT/UNTIL, with BYDAY as a weekday filter
//   ("every weekday").
//   Monthly covers DTSTART's day of the month, BYMONTHDAY ("15", "-1"
//   for the last day) or one ordinal BYDAY ("2TU", "-1FR").
//   Yearly covers DTSTART's date every year (birthdays, Christmas) and
//   BYMONTH + one ordinal BYDAY ("4th Thursday of November", "-1MO" for
//   the last Monday) with INTERVAL/COUNT/UNTIL -- what holiday feeds
//   like Apple's use for Thanksgiving/Memorial Day. Anything else
//   (FREQ=HOURLY, BYSETPOS, several BYDAY ordinals in one monthly rule)
//   falls back to a single occurrence from the master VEVENT's own
//   DTSTART rather than being expanded wrongly.
// - EXDATE (one occurrence deleted) and RECURRENCE-ID (one occurrence
//   moved or edited -- the override is its own VEVENT sharing the
//   master's UID) are honored, and STATUS:CANCELLED events are dropped.
// - Events that ended more than HIDE_PAST_EVENTS_AFTER_HOURS ago are
//   dropped (config.h); the end comes from DTEND or DURATION.
// - gzip-encoded responses are inflated on-device (Apple's holiday
//   feeds are always served that way).
// - DTSTART values with a UTC "Z" suffix are converted to local time via
//   the real POSIX TZ rule in effect (settings::timezone(), set by
//   main.cpp's startNtp() -- see config.h's TIMEZONE_POSIX comment),
//   which already accounts for DST on the correct calendar dates.
//   TZID-qualified or bare local values are taken as already-local.
#pragma once

#include <Arduino.h>
#include <time.h>

#include "config.h"

namespace calendar_feed {

struct Event {
  time_t start;
  bool allDay;
  char summary[64];
  // Parser bookkeeping for RECURRENCE-ID overrides (see parseIcs()):
  // a hash of the VEVENT's UID, and whether this event IS an override
  // (so it isn't removed along with the master occurrence it replaces).
  uint32_t uid = 0;
  bool isOverride = false;
};

struct Schedule {
  Event events[MAX_EVENTS];
  int count = 0;
  // Some candidate was dropped for lack of room (see addEvent()), so
  // there may be events past the last one held. Not the same as
  // count == MAX_EVENTS: removing RECURRENCE-ID-replaced occurrences
  // after the fact can leave fewer.
  bool truncated = false;
  bool isSample = false;
  bool isDemo = false;
};

// now: current local time, used to compute the sample events' dates and
// the fetch window ([today, today + SCHEDULE_DAYS_AHEAD)).
// url: the primary calendar feed; empty is fine (just means "none").
// holidaysUrl: a second feed (settings::holidaysUrl() -- Google's or
// Apple's public holidays, say) merged in alongside url's, sorted
// together into one Schedule; empty means none. The two feeds are
// fetched/parsed independently (so a broken/unset url doesn't block the
// holidays, and vice versa).
// Sample events (isSample = true) are returned only if NEITHER source
// produced anything, so the
// layout can be previewed/tested before anything real is configured.
// A "webcal://" URL (what you get from Apple Calendar's "Public
// Calendar" share link, among others) is normalized to "https://"
// before fetching -- webcal is a convention meaning exactly that, not a
// protocol HTTPClient understands on its own; left alone it fails to
// even begin() the request.
Schedule fetch(const char *url, const char *holidaysUrl,
               const struct tm &now);

// Fixed demo events (isDemo = true) for settings::demoEvents(): no
// holidays or all-day events, and nothing on the day after tomorrow so
// an empty day shows. Unlike the sample fallback, nothing is fetched.
Schedule demoEvents(const struct tm &now);

// "Today, <Weekday>" / "Tomorrow, <Weekday> MM/DD" / "<Weekday>, MM/DD",
// outSize must be at least 26
// ("Tomorrow, Wednesday 10/20" + NUL); render.cpp passes 32. `day`/`today` are day-granularity time_t (midnight).
void dayLabel(time_t day, time_t today, char *out, size_t outSize);

// "9:30 AM" (leading zero stripped) or "All day".
void timeLabel(const Event &e, char *out, size_t outSize);

} // namespace calendar_feed
