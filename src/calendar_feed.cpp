#include "calendar_feed.h"

#include <HTTPClient.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <miniz.h> // ESP32 ROM's inflate -- see inflateGzip()

#include "tls.h"

namespace calendar_feed {
namespace {

time_t midnightOf(const struct tm &t, int dayOffset = 0) {
  struct tm copy = t;
  copy.tm_hour = 0;
  copy.tm_min = 0;
  copy.tm_sec = 0;
  copy.tm_mday += dayOffset;
  copy.tm_isdst = -1;
  return mktime(&copy);
}

// Keeps the chronologically nearest MAX_EVENTS candidates seen so far,
// not just the first MAX_EVENTS encountered. That distinction matters
// now that a single weekly-recurring event can generate dozens of
// occurrences across the fetch window: without it, whichever recurring
// event's VEVENT the parser reaches first fills the whole array by
// itself (e.g. every Monday for the next year), silently crowding out
// a second recurring event (every Tuesday) -- or any other event --
// that appears later in the same feed, even though its occurrences are
// just as near or nearer in time. O(MAX_EVENTS) per call once full,
// which is fine: MAX_EVENTS is small (config.h, default 20).
void addEvent(Schedule &sched, const Event &e) {
  Event *target;
  if (sched.count < MAX_EVENTS) {
    target = &sched.events[sched.count];
    sched.count++;
  } else {
    sched.truncated = true;
    int worst = 0;
    for (int i = 1; i < sched.count; i++) {
      if (sched.events[i].start > sched.events[worst].start)
        worst = i;
    }
    if (e.start >= sched.events[worst].start)
      return; // not nearer than anything already kept -- drop it
    target = &sched.events[worst];
  }
  *target = e;
}

// Convenience form for the fixed sample/demo events.
void addEvent(Schedule &sched, time_t start, bool allDay, const char *summary) {
  Event e;
  e.start = start;
  e.allDay = allDay;
  strncpy(e.summary, summary, sizeof(e.summary) - 1);
  e.summary[sizeof(e.summary) - 1] = '\0';
  addEvent(sched, e);
}

void sortEvents(Schedule &sched) {
  // MAX_EVENTS is small (default 20) -- insertion sort is plenty.
  for (int i = 1; i < sched.count; i++) {
    Event key = sched.events[i];
    int j = i - 1;
    while (j >= 0 && sched.events[j].start > key.start) {
      sched.events[j + 1] = sched.events[j];
      j--;
    }
    sched.events[j + 1] = key;
  }
}

Schedule sampleEvents(const struct tm &now) {
  Schedule sched;
  sched.isSample = true;

  time_t today = midnightOf(now, 0);
  time_t tomorrow = midnightOf(now, 1);
  time_t dayAfter = midnightOf(now, 2);

  // Sample set: today/tomorrow/day-after,
  // one all-day event, so both the day-grouping and the weekday-name
  // fallback (for days beyond "Today"/"Tomorrow") show in the preview.
  struct Sample {
    time_t day;
    int hour, minute;
    const char *summary;
    bool allDay;
  };
  Sample samples[] = {
      {today, 0, 0, "Alex's Birthday", true},
      {today, 9, 0, "Team standup", false},
      {today, 12, 30, "Lunch with Sylvia", false},
      {today, 18, 0, "Yoga class", false},
      {tomorrow, 8, 30, "Dentist appointment", false},
      {tomorrow, 13, 0, "Project review meeting", false},
      {dayAfter, 10, 0, "Farmers market", false},
      {dayAfter, 15, 0, "Haircut", false},
  };
  for (auto &s : samples) {
    time_t start = s.day + s.hour * 3600 + s.minute * 60;
    addEvent(sched, start, s.allDay, s.summary);
  }
  sortEvents(sched);
  return sched;
}

// RFC5545 TEXT escaping: \\ -> \, \, -> ,, \; -> ;, \n or \N -> newline
// (we flatten to a space -- event titles are single-line here).
void unescapeText(char *s) {
  char *src = s, *dst = s;
  while (*src) {
    if (*src == '\\' && *(src + 1)) {
      char next = *(src + 1);
      if (next == 'n' || next == 'N')
        *dst++ = ' ';
      else
        *dst++ = next; // \\, \,, \;  -> literal char
      src += 2;
    } else {
      *dst++ = *src++;
    }
  }
  *dst = '\0';
}

// Days since 1970-01-01 for a proleptic-Gregorian y/m/d (m: 1-12).
// Howard Hinnant's well-known closed-form civil-calendar algorithm
// (http://howardhinnant.github.io/date_algorithms.html) -- used here,
// not mktime()/timegm(), because this project's timezone handling now
// goes through a real POSIX TZ string (settings::timezone(), see
// config.h's TIMEZONE_POSIX comment) rather than a plain numeric
// offset, so there's no longer a flat number to add to "undo" mktime()
// treating these fields as local. timegm() would be the normal fix,
// but it's genuinely absent from this ESP32-S3 build's newlib headers
// (checked, not assumed) -- hence doing the conversion directly instead
// of fighting the libc for it.
int64_t daysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  int64_t era = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe = static_cast<unsigned>(y - era * 400);
  unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

// Treats `t`'s fields as UTC (not local, unlike mktime()) and returns
// the matching time_t -- the UTC equivalent of mktime(), built from
// daysFromCivil() above since timegm() isn't available (see its
// comment).
time_t utcMktime(const struct tm &t) {
  int64_t days = daysFromCivil(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
  return (time_t)(days * 86400 + t.tm_hour * 3600 + t.tm_min * 60 + t.tm_sec);
}

// "YYYYMMDD" or "YYYYMMDDTHHMMSS" (optionally with a trailing 'Z').
// Returns false if `digits` doesn't look like a date.
bool parseDateTime(const String &value, time_t &outStart, bool &outAllDay) {
  // Value may carry no params (DTSTART:...) or already have params
  // stripped by the caller -- just the date/datetime token here.
  if (value.length() < 8)
    return false;
  struct tm t = {};
  t.tm_year = value.substring(0, 4).toInt() - 1900;
  t.tm_mon = value.substring(4, 6).toInt() - 1;
  t.tm_mday = value.substring(6, 8).toInt();
  t.tm_isdst = -1;

  if (value.length() >= 8 && (value.length() == 8 || value.charAt(8) != 'T')) {
    outAllDay = true;
    // All-day dates have no timezone component at all (just a
    // calendar date) -- midnight local, via the current TZ, same as
    // before.
    outStart = mktime(&t);
    return true;
  }
  if (value.length() < 15)
    return false;
  outAllDay = false;
  t.tm_hour = value.substring(9, 11).toInt();
  t.tm_min = value.substring(11, 13).toInt();
  t.tm_sec = value.substring(13, 15).toInt();
  // TZID-qualified or bare values are taken as already-local (see this
  // file's header comment) -> mktime(), which now correctly applies
  // the *real* TZ rule (including the right DST state for this exact
  // date) since startNtp() in main.cpp sets a proper POSIX TZ string,
  // not a flat offset. A "Z" suffix means UTC explicitly -> utcMktime(),
  // no local TZ involved at all, which is the whole point of "Z".
  outStart = value.endsWith("Z") ? utcMktime(t) : mktime(&t);
  return true;
}

// RFC5545 DURATION ("PT1H30M", "P1D", "P2W") -> seconds. False if it
// doesn't parse, or is negative (only alarm triggers use that).
bool parseDuration(const String &value, time_t &outSeconds) {
  int i = value.startsWith("+") ? 1 : 0;
  if (i >= (int)value.length() || value[i] != 'P')
    return false;
  time_t total = 0;
  long num = 0;
  bool haveNum = false;
  for (i++; i < (int)value.length(); i++) {
    char c = value[i];
    if (c >= '0' && c <= '9') {
      num = num * 10 + (c - '0');
      haveNum = true;
      continue;
    }
    if (c == 'T')
      continue;
    long unit;
    switch (c) {
    case 'W': unit = 7 * 86400; break;
    case 'D': unit = 86400; break;
    case 'H': unit = 3600; break;
    case 'M': unit = 60; break; // minutes -- DURATION has no months
    case 'S': unit = 1; break;
    default: return false;
    }
    if (!haveNum)
      return false;
    total += (time_t)num * unit;
    num = 0;
    haveNum = false;
  }
  if (haveNum)
    return false; // trailing digits with no unit
  outSeconds = total;
  return true;
}

// 32-bit FNV-1a -- matches RECURRENCE-ID overrides to their master by
// UID without keeping the (often 40-80 character) UID strings around.
uint32_t hashUid(const String &uid) {
  uint32_t h = 2166136261u;
  for (int i = 0; i < (int)uid.length(); i++) {
    h ^= (uint8_t)uid[i];
    h *= 16777619u;
  }
  return h;
}

// RRULE support: FREQ=DAILY, WEEKLY, MONTHLY and YEARLY are expanded
// (scope in calendar_feed.h's header comment). A rule this parser can't
// expand correctly falls back to a single occurrence at the master
// VEVENT's own DTSTART rather than being expanded wrongly.
struct Recurrence {
  bool daily = false;
  bool weekly = false;
  bool monthly = false;
  bool yearly = false;
  int interval = 1;    // every Nth day (or week, month, year)
  int count = 0;       // 0 = unbounded by COUNT
  time_t until = 0;    // 0 = unbounded by UNTIL
  uint8_t byDayMask = 0; // bit i (0=Sun..6=Sat) set -> that weekday is
                         // included; 0 (unset) means "just DTSTART's
                         // own weekday", the common case for a plain
                         // "every week" rule with no BYDAY at all.
                         // For FREQ=DAILY it's a filter instead (RFC5545
                         // "every weekday" = DAILY;BYDAY=MO,TU,WE,TH,FR);
                         // 0 there means every day.
  // FREQ=MONTHLY/YEARLY: BYMONTH (1-12, 0 = DTSTART's month; yearly
  // only) and the first BYDAY entry's ordinal + weekday ("4TH" -> 4,
  // Thursday; "-1MO" -> -1, Monday) -- the "Thanksgiving / Memorial
  // Day" pattern. byDayOrdinal 0 means no ordinal BYDAY: same day of
  // the month as DTSTART every month/year.
  int byMonth = 0;
  int byDayOrdinal = 0;
  int byDayWday = 0;
  // FREQ=MONTHLY only: BYMONTHDAY as bitmasks -- bit d of byMonthDayPos
  // for day d (1-31), bit n of byMonthDayNeg for the n-th day from the
  // end ("-1" = last day). Both 0 means no BYMONTHDAY.
  uint32_t byMonthDayPos = 0;
  uint32_t byMonthDayNeg = 0;
};

// Parses "FREQ=WEEKLY;INTERVAL=2;BYDAY=MO,WE;UNTIL=20261231T000000Z"
// (etc. -- order of parts isn't fixed in RFC5545). Anything this parser
// can't expand returns all FREQ flags false, telling the caller to fall
// back to the single-occurrence path.
Recurrence parseRRule(const String &value) {
  Recurrence r;
  if (value.indexOf("FREQ=DAILY") >= 0)
    r.daily = true;
  else if (value.indexOf("FREQ=WEEKLY") >= 0)
    r.weekly = true;
  else if (value.indexOf("FREQ=MONTHLY") >= 0)
    r.monthly = true;
  else if (value.indexOf("FREQ=YEARLY") >= 0)
    r.yearly = true;
  else
    return r;
  bool sawPlainByDay = false;
  int ordinalCount = 0;

  int start = 0;
  while (start < (int)value.length()) {
    int semi = value.indexOf(';', start);
    String part =
        semi < 0 ? value.substring(start) : value.substring(start, semi);
    int eq = part.indexOf('=');
    if (eq > 0) {
      String key = part.substring(0, eq);
      String val = part.substring(eq + 1);
      if (key == "INTERVAL") {
        r.interval = val.toInt();
        if (r.interval < 1)
          r.interval = 1;
      } else if (key == "COUNT") {
        r.count = val.toInt();
      } else if (key == "UNTIL") {
        bool untilAllDay;
        parseDateTime(val, r.until, untilAllDay);
      } else if (key == "BYMONTH") {
        r.byMonth = val.toInt(); // first value only; 0 if unparseable
        if (r.byMonth < 0 || r.byMonth > 12)
          r.byMonth = 0;
      } else if (key == "BYMONTHDAY") {
        int bstart = 0;
        while (bstart < (int)val.length()) {
          int comma = val.indexOf(',', bstart);
          int day = (comma < 0 ? val.substring(bstart)
                               : val.substring(bstart, comma))
                        .toInt();
          if (day >= 1 && day <= 31)
            r.byMonthDayPos |= 1u << day;
          else if (day <= -1 && day >= -31)
            r.byMonthDayNeg |= 1u << -day;
          if (comma < 0)
            break;
          bstart = comma + 1;
        }
      } else if (key == "BYSETPOS") {
        // "Last weekday of the month" and friends -- selects among the
        // expanded set, which nothing here models. Single occurrence.
        return Recurrence();
      } else if (key == "BYDAY") {
        int bstart = 0;
        while (bstart < (int)val.length()) {
          int comma = val.indexOf(',', bstart);
          String code = comma < 0 ? val.substring(bstart)
                                   : val.substring(bstart, comma);
          code.trim();
          // Two-letter weekday code, optionally prefixed with an
          // ordinal (monthly/yearly BYDAY use, e.g. "2MO") -- only the
          // trailing two letters matter for a weekly rule.
          if (code.length() >= 2) {
            String wd = code.substring(code.length() - 2);
            int idx = -1;
            if (wd == "SU") idx = 0;
            else if (wd == "MO") idx = 1;
            else if (wd == "TU") idx = 2;
            else if (wd == "WE") idx = 3;
            else if (wd == "TH") idx = 4;
            else if (wd == "FR") idx = 5;
            else if (wd == "SA") idx = 6;
            if (idx >= 0) {
              r.byDayMask |= (uint8_t)(1 << idx);
              // Monthly/yearly rules use the ordinal ("4TH", "-1MO");
              // only the first entry is kept -- one weekday per rule is
              // all a holiday-style rule ever needs.
              int ordinal = code.substring(0, code.length() - 2).toInt();
              if (ordinal == 0) {
                sawPlainByDay = true;
              } else {
                ordinalCount++;
                if (r.byDayOrdinal == 0) {
                  r.byDayOrdinal = ordinal;
                  r.byDayWday = idx;
                }
              }
            }
          }
          if (comma < 0)
            break;
          bstart = comma + 1;
        }
      }
    }
    if (semi < 0)
      break;
    start = semi + 1;
  }
  // A yearly rule with a plain BYDAY ("every Monday in January") would
  // need multiple occurrences per year -- not supported; fall back to
  // the single occurrence rather than expand it wrongly.
  if (r.yearly && sawPlainByDay && r.byDayOrdinal == 0)
    r.yearly = false;
  // Same for monthly: a plain BYDAY ("every Monday"), several ordinals
  // ("1st and 3rd Monday"), or BYDAY combined with BYMONTHDAY ("Friday
  // the 13th") all need more than the one-rule model below.
  if (r.monthly &&
      (sawPlainByDay || ordinalCount > 1 ||
       (r.byDayOrdinal != 0 && (r.byMonthDayPos || r.byMonthDayNeg))))
    r.monthly = false;
  return r;
}

// 0=Sun..6=Sat for a proleptic-Gregorian date (1970-01-01 was a
// Thursday).
int weekdayOf(int y, int m, int d) {
  int64_t days = daysFromCivil(y, m, d);
  return (int)(((days % 7) + 7 + 4) % 7);
}

int daysInMonth(int y, int m) {
  int ny = m == 12 ? y + 1 : y, nm = m == 12 ? 1 : m + 1;
  return (int)(daysFromCivil(ny, nm, 1) - daysFromCivil(y, m, 1));
}

// Day of month of the `ordinal`-th `wday` in y/m (ordinal < 0 counts from
// the end: -1 = last). 0 if that month has no such day (a 5th Monday).
int nthWeekdayOfMonth(int y, int m, int wday, int ordinal) {
  int dim = daysInMonth(y, m);
  int day;
  if (ordinal > 0) {
    day = 1 + (wday - weekdayOf(y, m, 1) + 7) % 7 + (ordinal - 1) * 7;
  } else {
    day = dim - (weekdayOf(y, m, dim) - wday + 7) % 7 + (ordinal + 1) * 7;
  }
  return (day >= 1 && day <= dim) ? day : 0;
}

// EXDATEs kept per VEVENT. Only ones inside the fetch window are stored
// (one outside it can't match anything that would be shown), so this is
// generous even for a long-running series with many deletions.
constexpr int MAX_EXDATES = 32;

// One parsed VEVENT, as the expanders below need it.
struct Master {
  time_t start = 0;    // DTSTART
  time_t duration = 0; // DTEND - DTSTART, or DURATION (see parseIcs())
  bool allDay = false;
  bool isUtc = false;  // DTSTART had a "Z" suffix -- see expandWeekly()
  uint32_t uid = 0;
  bool isOverride = false; // has a RECURRENCE-ID
  const char *summary = "";
  time_t exdates[MAX_EXDATES];
  int exdateCount = 0;
};

// Which occurrences make it into the Schedule: those starting in
// [start, end) that hadn't already ended before endedCutoff (now minus
// HIDE_PAST_EVENTS_AFTER_HOURS).
struct Window {
  time_t start, end;
  time_t endedCutoff;
};

// Adds one occurrence of `m` starting at occStart, unless it's outside
// the window, ended too long ago, or deleted by an EXDATE. The
// expanders still count an EXDATE'd occurrence toward COUNT before
// calling this -- RFC5545 applies EXDATE after the rule's own limits.
void emit(Schedule &sched, const Master &m, time_t occStart,
          const Window &w) {
  if (occStart < w.start || occStart >= w.end)
    return;
  if (occStart + m.duration < w.endedCutoff)
    return;
  for (int i = 0; i < m.exdateCount; i++) {
    if (m.exdates[i] == occStart)
      return;
  }
  Event e;
  e.start = occStart;
  e.allDay = m.allDay;
  strncpy(e.summary, m.summary, sizeof(e.summary) - 1);
  e.summary[sizeof(e.summary) - 1] = '\0';
  e.uid = m.uid;
  e.isOverride = m.isOverride;
  addEvent(sched, e);
}

// FREQ=YEARLY counterpart of expandWeekly() below: one occurrence per
// (INTERVAL-th) year, either on DTSTART's month/day ("Christmas",
// birthdays) or on the BYDAY ordinal weekday of BYMONTH ("4th Thursday
// of November"). COUNT/UNTIL honored. A Feb 29 DTSTART is skipped in
// non-leap years (RFC5545: invalid dates are ignored, not rolled over).
// Same local-vs-UTC handling as expandWeekly().
void expandYearly(Schedule &sched, const Master &m, const Recurrence &rec,
                  const Window &w) {
  struct tm startTm;
  if (m.isUtc)
    gmtime_r(&m.start, &startTm);
  else
    localtime_r(&m.start, &startTm);
  int month = rec.byMonth ? rec.byMonth : startTm.tm_mon + 1;

  int occurrenceIndex = 0;
  for (int yearOffset = 0; yearOffset < 200; yearOffset += rec.interval) {
    int year = startTm.tm_year + 1900 + yearOffset;
    int day;
    if (rec.byDayOrdinal != 0) {
      day = nthWeekdayOfMonth(year, month, rec.byDayWday, rec.byDayOrdinal);
      if (day == 0)
        continue;
    } else {
      day = startTm.tm_mday;
      if (day > daysInMonth(year, month))
        continue;
    }

    struct tm occTm = startTm;
    occTm.tm_year = year - 1900;
    occTm.tm_mon = month - 1;
    occTm.tm_mday = day;
    occTm.tm_isdst = -1;
    time_t occStart = m.isUtc ? utcMktime(occTm) : mktime(&occTm);
    if (occStart < m.start)
      continue; // BYDAY date landing before DTSTART in its first year
    if (occStart > w.end)
      break;

    occurrenceIndex++;
    if (rec.count > 0 && occurrenceIndex > rec.count)
      break;
    if (rec.until != 0 && occStart > rec.until)
      break;

    emit(sched, m, occStart, w);
  }
}

// FREQ=MONTHLY: every INTERVAL-th month, on DTSTART's day of the month,
// the BYMONTHDAY days, or the one BYDAY ordinal weekday ("2nd Tuesday").
// A month without that day (the 31st in a 30-day month, a 5th Monday)
// is skipped, not rolled over -- RFC5545, same as expandYearly().
// Same local-vs-UTC handling as expandWeekly().
void expandMonthly(Schedule &sched, const Master &m, const Recurrence &rec,
                   const Window &w) {
  struct tm startTm;
  if (m.isUtc)
    gmtime_r(&m.start, &startTm);
  else
    localtime_r(&m.start, &startTm);
  int startYear = startTm.tm_year + 1900, startMonth0 = startTm.tm_mon;

  int occurrenceIndex = 0;
  // ~50 years of months -- the same kind of safety net as
  // expandWeekly()'s MAX_DAY_OFFSET; the window-end check is what
  // actually stops this.
  for (int monthOffset = 0; monthOffset < 600; monthOffset += rec.interval) {
    int year = startYear + (startMonth0 + monthOffset) / 12;
    int month = (startMonth0 + monthOffset) % 12 + 1;
    int dim = daysInMonth(year, month);
    int ordinalDay = rec.byDayOrdinal != 0
                         ? nthWeekdayOfMonth(year, month, rec.byDayWday,
                                             rec.byDayOrdinal)
                         : 0;

    // Ascending, so COUNT counts occurrences in date order.
    for (int day = 1; day <= dim; day++) {
      bool match;
      if (rec.byDayOrdinal != 0)
        match = day == ordinalDay;
      else if (rec.byMonthDayPos || rec.byMonthDayNeg)
        match = (rec.byMonthDayPos & (1u << day)) ||
                (rec.byMonthDayNeg & (1u << (dim - day + 1)));
      else
        match = day == startTm.tm_mday;
      if (!match)
        continue;

      struct tm occTm = startTm;
      occTm.tm_year = year - 1900;
      occTm.tm_mon = month - 1;
      occTm.tm_mday = day;
      occTm.tm_isdst = -1;
      time_t occStart = m.isUtc ? utcMktime(occTm) : mktime(&occTm);
      if (occStart < m.start)
        continue; // earlier day in DTSTART's own month
      if (occStart > w.end)
        return;

      occurrenceIndex++;
      if (rec.count > 0 && occurrenceIndex > rec.count)
        return;
      if (rec.until != 0 && occStart > rec.until)
        return;

      emit(sched, m, occStart, w);
    }
  }
}

// Adds every occurrence of a FREQ=WEEKLY event that falls within the
// window as its own Event. `m.start`/`m.isUtc` are the event's
// already-resolved first occurrence and whether its DTSTART carried a
// "Z" suffix (see parseDateTime) -- isUtc matters here because stepping
// a week forward correctly differs by case: UTC has no DST, so adding
// exact days is safe, but a local date must be re-resolved through
// mktime() (not flat time_t arithmetic) on each candidate day so the
// wall-clock hour survives a DST transition -- same reasoning as
// parseDateTime/utcMktime above.
void expandWeekly(Schedule &sched, const Master &m, const Recurrence &rec,
                  const Window &w) {
  struct tm startTm;
  if (m.isUtc)
    gmtime_r(&m.start, &startTm);
  else
    localtime_r(&m.start, &startTm);

  int startWday = startTm.tm_wday; // 0=Sun..6=Sat, matches BYDAY's idx
  uint8_t byDayMask =
      rec.byDayMask ? rec.byDayMask : (uint8_t)(1 << startWday);
  // RFC5545's default week start (WKST=MO) -- a non-default WKST isn't
  // supported, same scoped-down approach as the rest of this parser.
  int daysSinceMonday0 = (startWday + 6) % 7;
  int hour = startTm.tm_hour, minute = startTm.tm_min, sec = startTm.tm_sec;

  int occurrenceIndex = 0;
  // ~10 years of days -- a safety net against a malformed/huge COUNT
  // or UNTIL, not a real limit; the window-end check below is what
  // actually stops this in the normal case.
  constexpr int MAX_DAY_OFFSET = 3660;

  for (int dayOffset = 0; dayOffset <= MAX_DAY_OFFSET; dayOffset++) {
    int wday = (startWday + dayOffset) % 7;
    int weekIndex = (daysSinceMonday0 + dayOffset) / 7;
    if (!(byDayMask & (1 << wday)) || weekIndex % rec.interval != 0)
      continue;

    struct tm occTm = startTm;
    occTm.tm_mday += dayOffset;
    occTm.tm_hour = hour;
    occTm.tm_min = minute;
    occTm.tm_sec = sec;
    occTm.tm_isdst = -1;
    time_t occStart = m.isUtc ? utcMktime(occTm) : mktime(&occTm);

    // Approximate (a day can be off by an hour right around a DST
    // transition), but only ever used to decide "are we past the
    // window" -- that answer doesn't change from being an hour off.
    if (occStart > w.end)
      break;

    occurrenceIndex++;
    if (rec.count > 0 && occurrenceIndex > rec.count)
      break;
    if (rec.until != 0 && occStart > rec.until)
      break;

    emit(sched, m, occStart, w);
  }
}

// FREQ=DAILY counterpart of expandWeekly() above: every INTERVAL-th day
// from DTSTART, optionally filtered to BYDAY's weekdays. COUNT counts
// only occurrences that pass the filter (RFC5545). Same local-vs-UTC
// handling as expandWeekly(): a local date is re-resolved through
// mktime() each day so the wall-clock time survives DST transitions.
void expandDaily(Schedule &sched, const Master &m, const Recurrence &rec,
                 const Window &w) {
  struct tm startTm;
  if (m.isUtc)
    gmtime_r(&m.start, &startTm);
  else
    localtime_r(&m.start, &startTm);

  int startWday = startTm.tm_wday;
  int hour = startTm.tm_hour, minute = startTm.tm_min, sec = startTm.tm_sec;

  int occurrenceIndex = 0;
  // Same ~10-year safety net as expandWeekly(). An open-ended daily
  // series that began long ago still has to walk forward from DTSTART
  // to reach the window -- fine at one mktime() per day for a decade.
  constexpr int MAX_DAY_OFFSET = 3660;

  for (int dayOffset = 0; dayOffset <= MAX_DAY_OFFSET;
       dayOffset += rec.interval) {
    int wday = (startWday + dayOffset) % 7;
    if (rec.byDayMask && !(rec.byDayMask & (1 << wday)))
      continue;

    struct tm occTm = startTm;
    occTm.tm_mday += dayOffset;
    occTm.tm_hour = hour;
    occTm.tm_min = minute;
    occTm.tm_sec = sec;
    occTm.tm_isdst = -1;
    time_t occStart = m.isUtc ? utcMktime(occTm) : mktime(&occTm);

    if (occStart > w.end)
      break;

    occurrenceIndex++;
    if (rec.count > 0 && occurrenceIndex > rec.count)
      break;
    if (rec.until != 0 && occStart > rec.until)
      break;

    emit(sched, m, occStart, w);
  }
}

// Splits "NAME;params:value" (or "NAME:value") into name and value.
// The separator is the first colon outside double quotes: RFC5545
// param values may be quoted and contain colons, e.g. Outlook's
// TZID="(UTC-05:00) Eastern Time (US & Canada)".
void splitProperty(const String &line, String &name, String &value) {
  int colon = -1;
  bool quoted = false;
  for (int i = 0; i < (int)line.length(); i++) {
    char c = line[i];
    if (c == '"')
      quoted = !quoted;
    else if (c == ':' && !quoted) {
      colon = i;
      break;
    }
  }
  if (colon < 0) {
    name = line;
    value = "";
    return;
  }
  String nameAndParams = line.substring(0, colon);
  int semi = nameAndParams.indexOf(';');
  name = semi >= 0 ? nameAndParams.substring(0, semi) : nameAndParams;
  value = line.substring(colon + 1);
}

// http: the live connection `stream` reads from, or nullptr when
// `stream` is an in-memory buffer (a decompressed gzip body -- see
// fetchOne()), in which case it just reads until the buffer runs out.
Schedule parseIcs(HTTPClient *http, Stream &stream, const struct tm &now,
                   size_t &bytesRead) {
  Schedule sched;
  sched.isSample = false;

  struct tm nowCopy = now;
  Window window;
  window.start = midnightOf(now, 0);
  window.end = midnightOf(now, SCHEDULE_DAYS_AHEAD);
  window.endedCutoff =
      mktime(&nowCopy) - (time_t)HIDE_PAST_EVENTS_AFTER_HOURS * 3600;

  bool inEvent = false;
  // Depth of components nested inside the current VEVENT (VALARM,
  // mostly). Their properties -- an alarm's own DURATION or SUMMARY --
  // must not be taken as the event's.
  int nestedDepth = 0;
  bool haveStart = false;
  Master master;
  char eventSummary[64] = "(no title)";
  String eventRRule; // raw RRULE value; empty means not recurring
  time_t eventEnd = 0, eventDuration = 0;
  bool haveEnd = false, haveDuration = false;
  time_t recurrenceId = 0;
  bool haveRecurrenceId = false;
  bool cancelled = false;

  // RECURRENCE-ID overrides seen in this feed (UID hash + the original
  // start of the occurrence they replace). The master's copy of that
  // occurrence is removed once the whole feed is read, since the master
  // and its overrides can come in either order. Only overrides of an
  // occurrence inside the window are kept -- no others can match.
  constexpr int MAX_OVERRIDES = 32;
  struct Override {
    uint32_t uid;
    time_t replaces;
  } overrides[MAX_OVERRIDES];
  int overrideCount = 0;

  String logical; // unfolded logical line being assembled
  unsigned long lastByte = millis();

  auto processLine = [&](const String &raw) {
    if (raw.length() == 0)
      return;
    String name, value;
    splitProperty(raw, name, value);
    if (name == "BEGIN" && value == "VEVENT") {
      inEvent = true;
      nestedDepth = 0;
      haveStart = false;
      master = Master();
      eventRRule = "";
      haveEnd = haveDuration = haveRecurrenceId = cancelled = false;
      strcpy(eventSummary, "(no title)");
    } else if (name == "END" && value == "VEVENT") {
      if (inEvent && haveStart) {
        if (haveRecurrenceId && overrideCount < MAX_OVERRIDES &&
            recurrenceId >= window.start && recurrenceId < window.end) {
          overrides[overrideCount++] = {master.uid, recurrenceId};
        }
        // No DTEND/DURATION: a timed event ends when it starts, an
        // all-day one at the end of its day (RFC5545 3.6.1).
        master.duration = haveDuration ? eventDuration
                          : haveEnd    ? eventEnd - master.start
                          : master.allDay ? 86400
                                          : 0;
        master.summary = eventSummary;
        master.isOverride = haveRecurrenceId;
        // A cancelled override still recorded its RECURRENCE-ID above,
        // so the master's copy of that occurrence goes away too.
        Recurrence rec;
        if (eventRRule.length() > 0)
          rec = parseRRule(eventRRule);
        if (cancelled) {
          // nothing to show
        } else if (rec.daily) {
          expandDaily(sched, master, rec, window);
        } else if (rec.weekly) {
          expandWeekly(sched, master, rec, window);
        } else if (rec.monthly) {
          expandMonthly(sched, master, rec, window);
        } else if (rec.yearly) {
          expandYearly(sched, master, rec, window);
        } else {
          emit(sched, master, master.start, window); // one-off, or an
                                                     // unexpandable rule
        }
      }
      inEvent = false;
    } else if (!inEvent) {
      return;
    } else if (name == "BEGIN") {
      nestedDepth++;
    } else if (name == "END") {
      if (nestedDepth > 0)
        nestedDepth--;
    } else if (nestedDepth > 0) {
      return; // a VALARM's (etc.) property, not the event's
    } else if (name == "SUMMARY") {
      value.toCharArray(eventSummary, sizeof(eventSummary));
      unescapeText(eventSummary);
    } else if (name == "DTSTART") {
      if (parseDateTime(value, master.start, master.allDay)) {
        haveStart = true;
        master.isUtc = value.endsWith("Z");
      }
    } else if (name == "DTEND") {
      bool endAllDay;
      haveEnd = parseDateTime(value, eventEnd, endAllDay);
    } else if (name == "DURATION") {
      haveDuration = parseDuration(value, eventDuration);
    } else if (name == "RRULE") {
      eventRRule = value;
    } else if (name == "UID") {
      master.uid = hashUid(value);
    } else if (name == "RECURRENCE-ID") {
      bool ridAllDay;
      haveRecurrenceId = parseDateTime(value, recurrenceId, ridAllDay);
    } else if (name == "STATUS") {
      cancelled = value == "CANCELLED";
    } else if (name == "EXDATE") {
      // May list several comma-separated dates, and may repeat.
      int vstart = 0;
      while (vstart < (int)value.length()) {
        int comma = value.indexOf(',', vstart);
        String one = comma < 0 ? value.substring(vstart)
                               : value.substring(vstart, comma);
        time_t ex;
        bool exAllDay;
        if (parseDateTime(one, ex, exAllDay) && ex >= window.start &&
            ex < window.end && master.exdateCount < MAX_EXDATES)
          master.exdates[master.exdateCount++] = ex;
        if (comma < 0)
          break;
        vstart = comma + 1;
      }
    }
  };

  // http.connected() stays true while the socket is open; once the server
  // closes it cleanly (the normal end of a Content-Length response) this
  // goes false, and the loop should exit as soon as any buffered bytes
  // are drained -- not sit out a stall timeout that only matters while
  // the socket is still open.
  auto connected = [&]() { return http && http->connected(); };
  while (connected() || stream.available()) {
    if (!stream.available()) {
      if (connected() && millis() - lastByte > 15000)
        break; // stalled connection, still open
      delay(1);
      continue;
    }
    lastByte = millis();
    String raw = stream.readStringUntil('\n');
    bytesRead += raw.length() + 1;
    // Check for a fold before trim(), which strips the leading space
    // that marks one.
    bool folded = raw.length() > 0 && (raw[0] == ' ' || raw[0] == '\t');
    if (folded) {
      // Only the one fold character goes -- any further leading
      // whitespace is real content (a space between two words).
      if (raw.endsWith("\r"))
        raw = raw.substring(0, raw.length() - 1);
      logical += raw.substring(1); // folded continuation
      continue;
    }
    raw.trim(); // drop trailing \r (and any stray whitespace)
    if (logical.length() > 0)
      processLine(logical);
    logical = raw;
    // The feed's last line -- stop here rather than wait on the socket.
    // fetchOne() asks the server to close after the response, but if one
    // keeps it open anyway, the loop above would otherwise sit out its
    // full 15s stall timeout with the radio on.
    if (raw == "END:VCALENDAR")
      break;
    // No early exit once sched.count reaches MAX_EVENTS: addEvent() now
    // keeps the chronologically nearest candidates (see its comment),
    // which requires actually seeing every event in the feed -- an
    // event further down that's nearer in time than something already
    // held needs the chance to evict it. Bounded anyway by the stall
    // timeout above and this being a streamed (not buffered) parse.
  }
  if (logical.length() > 0)
    processLine(logical);

  // Remove each master occurrence that an override replaced (the
  // override itself was added on its own, at its possibly-new time).
  // Done after the fact, so a replaced occurrence may already have used
  // up a MAX_EVENTS slot that the furthest-out candidate then lost --
  // only ever the furthest-out one, and addEvent() has set truncated
  // in that case so render.cpp doesn't call the days past it empty.
  int kept = 0;
  for (int i = 0; i < sched.count; i++) {
    const Event &e = sched.events[i];
    bool replaced = false;
    for (int j = 0; j < overrideCount && !e.isOverride; j++) {
      if (overrides[j].uid == e.uid && overrides[j].replaces == e.start) {
        replaced = true;
        break;
      }
    }
    if (!replaced)
      sched.events[kept++] = e;
  }
  sched.count = kept;

  sortEvents(sched);
  return sched;
}

// Read-only Stream over a byte buffer, so a decompressed feed goes
// through the exact same parseIcs() line handling as a streamed one.
class MemoryStream : public Stream {
public:
  MemoryStream(const uint8_t *data, size_t len) : data_(data), len_(len) {
    setTimeout(0); // never wait for bytes that can't arrive
  }
  int available() override { return (int)(len_ - pos_); }
  int read() override { return pos_ < len_ ? data_[pos_++] : -1; }
  int peek() override { return pos_ < len_ ? data_[pos_] : -1; }
  size_t write(uint8_t) override { return 0; }

private:
  const uint8_t *data_;
  size_t len_;
  size_t pos_ = 0;
};

// Upper bounds for the gzip path, which (unlike the streamed path)
// holds the whole feed in memory. PSRAM has 8 MB; real holiday feeds are
// tens of KB (Apple's US one: 6 KB compressed, 39 KB inflated).
constexpr size_t GZIP_MAX_COMPRESSED = 512 * 1024;
constexpr size_t GZIP_MAX_INFLATED = 2 * 1024 * 1024;

// Reads the whole response body into a PSRAM buffer (caller frees).
// Returns nullptr on overflow or allocation failure.
uint8_t *readBody(HTTPClient &http, size_t &len) {
  Stream &stream = http.getStream();
  size_t cap = 16 * 1024;
  uint8_t *buf = (uint8_t *)ps_malloc(cap);
  len = 0;
  unsigned long lastByte = millis();
  while (buf && (http.connected() || stream.available())) {
    int n = stream.available();
    if (n <= 0) {
      if (millis() - lastByte > 15000)
        break; // stalled
      delay(1);
      continue;
    }
    lastByte = millis();
    if (len + n > cap) {
      if (cap >= GZIP_MAX_COMPRESSED) {
        free(buf);
        return nullptr;
      }
      cap *= 2;
      uint8_t *grown = (uint8_t *)ps_realloc(buf, cap);
      if (!grown) {
        free(buf);
        return nullptr;
      }
      buf = grown;
    }
    len += stream.readBytes(buf + len, min((size_t)n, cap - len));
  }
  return buf;
}

// Inflates a gzip member (RFC 1952) with the ROM's miniz tinfl. Header
// flags are walked to find where the raw deflate data starts; the
// trailer's ISIZE gives the exact output size, so one non-wrapping
// buffer holds it all. The decompressor state (~11 KB) is heap-allocated
// rather than letting the mem_to_mem helper put it on the loop task's
// stack. Returns a PSRAM buffer (caller frees) or nullptr.
uint8_t *inflateGzip(const uint8_t *in, size_t inLen, size_t &outLen) {
  if (inLen < 18 || in[0] != 0x1f || in[1] != 0x8b || in[2] != 8)
    return nullptr;
  uint8_t flags = in[3];
  size_t pos = 10;
  if (flags & 0x04) // FEXTRA
    pos += 2 + (in[pos] | (in[pos + 1] << 8));
  if (flags & 0x08) // FNAME
    while (pos < inLen && in[pos++]) {}
  if (flags & 0x10) // FCOMMENT
    while (pos < inLen && in[pos++]) {}
  if (flags & 0x02) // FHCRC
    pos += 2;
  if (pos + 8 > inLen)
    return nullptr;
  size_t isize = in[inLen - 4] | (in[inLen - 3] << 8) |
                 (in[inLen - 2] << 16) | ((size_t)in[inLen - 1] << 24);
  if (isize == 0 || isize > GZIP_MAX_INFLATED)
    return nullptr;

  uint8_t *out = (uint8_t *)ps_malloc(isize);
  tinfl_decompressor *inflator =
      (tinfl_decompressor *)malloc(sizeof(tinfl_decompressor));
  if (!out || !inflator) {
    free(out);
    free(inflator);
    return nullptr;
  }
  tinfl_init(inflator);
  size_t srcLen = inLen - pos - 8, dstLen = isize;
  tinfl_status status =
      tinfl_decompress(inflator, in + pos, &srcLen, out, out, &dstLen,
                       TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
  free(inflator);
  if (status != TINFL_STATUS_DONE || dstLen != isize) {
    free(out);
    return nullptr;
  }
  outLen = dstLen;
  return out;
}

// Fetches and parses one feed into `sched`. Returns false (sched left
// untouched) if rawUrl is empty or the fetch/parse didn't produce a
// usable response -- callers decide what "nothing" means (sample
// fallback, or just "this one source had nothing").
bool fetchOne(const char *rawUrl, const struct tm &now, Schedule &sched) {
  if (!rawUrl || strlen(rawUrl) == 0)
    return false;

  // "webcal://" means "fetch this exactly like https" by long-standing
  // convention (every calendar app does this substitution) -- it's not
  // a real network protocol, and HTTPClient has no idea what it is.
  // Left as-is, this fails to even begin() the request, silently from
  // the user's point of view (only a serial log line). strncasecmp,
  // not strncmp: Apple's own share links are lowercase, but nothing
  // guarantees every "webcal" producer is.
  String url = rawUrl;
  if (strncasecmp(rawUrl, "webcal://", 9) == 0) {
    url = "https://" + url.substring(9);
  }

  WiFiClientSecure secureClient;
  WiFiClient plainClient;
  HTTPClient http;
  bool isHttps = url.startsWith("https://");
  bool began;
  if (isHttps) {
    tls::useTrustedRoots(secureClient); // verify the certificate -- tls.h
    began = http.begin(secureClient, url);
  } else {
    began = http.begin(plainClient, url);
  }
  if (!began) {
    Serial.println("calendar_feed: HTTPClient begin() failed");
    return false;
  }

  // HTTP/1.0, on purpose, for two reasons: it makes HTTPClient send
  // "Connection: close" instead of its default keep-alive, so the
  // server ends the socket right after the body and parseIcs()'s
  // http.connected() loop exits immediately (with keep-alive it waited
  // out a 15s stall timeout per feed -- radio on the whole time, the
  // biggest single cost of a deep-sleep wake); and it rules out chunked
  // transfer encoding, whose framing getStream() passes through raw --
  // a chunk boundary landing mid-line would split an event's SUMMARY or
  // DTSTART into junk lines.
  http.useHTTP10(true);
  // Some feeds arrive gzip-compressed no matter what the request says --
  // Apple's holiday calendars send Content-Encoding: gzip even to an
  // explicit "Accept-Encoding: identity" (checked with curl). Those get
  // buffered and inflated whole; everything else streams as before.
  const char *headerKeys[] = {"Content-Encoding"};
  http.collectHeaders(headerKeys, 1);

  unsigned long startMs = millis();
  int status = http.GET();
  if (status < 0) {
    // No connection, or a certificate that didn't verify (tls.h).
    Serial.printf("calendar_feed: connection failed: %s\n",
                  HTTPClient::errorToString(status).c_str());
    http.end();
    return false;
  }
  if (status != 200) {
    Serial.printf("calendar_feed: feed returned HTTP %d\n", status);
    http.end();
    return false;
  }

  size_t bytesRead = 0;
  if (http.header("Content-Encoding").equalsIgnoreCase("gzip")) {
    size_t compressedLen = 0;
    uint8_t *compressed = readBody(http, compressedLen);
    http.end();
    size_t inflatedLen = 0;
    uint8_t *inflated =
        compressed ? inflateGzip(compressed, compressedLen, inflatedLen)
                   : nullptr;
    free(compressed);
    if (!inflated) {
      Serial.printf("calendar_feed: couldn't read gzip feed (%u bytes "
                    "compressed)\n",
                    (unsigned)compressedLen);
      return false;
    }
    MemoryStream mem(inflated, inflatedLen);
    sched = parseIcs(nullptr, mem, now, bytesRead);
    free(inflated);
    Serial.printf("calendar_feed: %u bytes (gzip, %u compressed), %d "
                  "event(s) in %lu ms\n",
                  (unsigned)bytesRead, (unsigned)compressedLen, sched.count,
                  millis() - startMs);
    return true;
  }

  sched = parseIcs(&http, http.getStream(), now, bytesRead);
  http.end();
  Serial.printf("calendar_feed: %u bytes, %d event(s) in %lu ms\n",
                (unsigned)bytesRead, sched.count, millis() - startMs);
  return true;
}

// Copies src's events into dst -- used to merge the holidays feed in
// alongside the primary one before the combined set is sorted. No
// `dst.count < MAX_EVENTS` guard on the loop itself: addEvent() already
// keeps the nearest MAX_EVENTS candidates once full (see its comment),
// which needs every src event to get a look, not just enough to fill
// dst's array for the first time.
void mergeInto(Schedule &dst, const Schedule &src) {
  dst.truncated |= src.truncated;
  for (int i = 0; i < src.count; i++) {
    addEvent(dst, src.events[i]);
  }
}

} // namespace

Schedule fetch(const char *rawUrl, const char *holidaysUrl,
                const struct tm &now) {
  Schedule combined;
  combined.isSample = false;
  bool gotAny = false;

  Schedule primary;
  if (fetchOne(rawUrl, now, primary)) {
    mergeInto(combined, primary);
    gotAny = true;
  }

  if (holidaysUrl && holidaysUrl[0]) {
    Schedule holidays;
    if (fetchOne(holidaysUrl, now, holidays)) {
      mergeInto(combined, holidays);
      gotAny = true;
    }
  }

  if (!gotAny)
    return sampleEvents(now);

  sortEvents(combined);
  return combined;
}

Schedule demoEvents(const struct tm &now) {
  Schedule sched;
  sched.isDemo = true;

  struct Demo {
    int dayOffset, hour, minute;
    const char *summary;
  };
  // Day 2 (the day after tomorrow) is left empty on purpose.
  Demo demos[] = {
      {0, 9, 0, "Morning walk"},
      {0, 11, 30, "Doctor's appointment"},
      {0, 15, 0, "Call with Sam"},
      {1, 10, 0, "Grocery pickup"},
      {1, 14, 0, "Book club"},
      {3, 9, 30, "Physical therapy"},
      {3, 18, 0, "Dinner with family"},
      {4, 13, 0, "Library visit"},
      {5, 10, 0, "Church service"},
  };
  for (auto &d : demos) {
    time_t start = midnightOf(now, d.dayOffset) + d.hour * 3600 + d.minute * 60;
    addEvent(sched, start, false, d.summary);
  }
  sortEvents(sched);
  return sched;
}

void dayLabel(time_t day, time_t today, char *out, size_t outSize) {
  double diffDays = round((double)(day - today) / 86400.0);
  // Straight into out (32 bytes from render.cpp), not a smaller scratch
  // buffer: a 16-byte one here used to clip "Wednesday, 10/21" (16 chars
  // + NUL) to "Wednesday, 10/2". The longest label is now "Tomorrow,
  // Wednesday 10/20" (25 chars, ~267px in Bold10pt of the 448px column).
  // Today/Tomorrow carry the weekday (and Tomorrow the date) so they
  // can't be misread as just "some day soon".
  const char *fmt = diffDays == 0   ? "Today, %A"
                    : diffDays == 1 ? "Tomorrow, %A %m/%d"
                                    : "%A, %m/%d";
  struct tm t;
  localtime_r(&day, &t);
  if (strftime(out, outSize, fmt, &t) == 0 && outSize > 0)
    out[0] = '\0';
}

void timeLabel(const Event &e, char *out, size_t outSize) {
  if (e.allDay) {
    snprintf(out, outSize, "All day");
    return;
  }
  struct tm t;
  localtime_r(&e.start, &t);
  char buf[16];
  strftime(buf, sizeof(buf), "%I:%M %p", &t);
  const char *trimmed = (buf[0] == '0') ? buf + 1 : buf;
  snprintf(out, outSize, "%s", trimmed);
}

} // namespace calendar_feed
