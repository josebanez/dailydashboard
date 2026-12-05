#include "settings_server.h"

#include <SHA2Builder.h>
#include <Update.h>
#include <WebServer.h>
#include <WiFi.h>

#include "config.h" // HOLIDAYS_URL (shown as blank) and the *_HOLIDAYS_URLs
#include "settings.h"

namespace settings_server {
namespace {

WebServer server(80);

// One representative city per US time zone, each mapped to its real
// POSIX TZ rule string (encodes both the UTC offset and the actual DST
// transition dates -- see config.h's TIMEZONE_POSIX comment for why
// that matters). Verified against github.com/nayarsystems/posix_tz_db
// rather than recalled from memory. Hawaii has no DST, hence no second
// rule part.
struct CityTz {
  const char *label;
  const char *tz;
};

constexpr CityTz CITY_TIMEZONES[] = {
    {"Eastern (New York)", "EST5EDT,M3.2.0,M11.1.0"},
    {"Central (Chicago)", "CST6CDT,M3.2.0,M11.1.0"},
    {"Mountain (Denver)", "MST7MDT,M3.2.0,M11.1.0"},
    {"Pacific (Los Angeles)", "PST8PDT,M3.2.0,M11.1.0"},
    {"Alaska (Anchorage)", "AKST9AKDT,M3.2.0,M11.1.0"},
    {"Hawaii (Honolulu)", "HST10"},
};
constexpr int NUM_CITY_TIMEZONES =
    sizeof(CITY_TIMEZONES) / sizeof(CITY_TIMEZONES[0]);

String htmlEscape(const String &s) {
  String out;
  out.reserve(s.length());
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    switch (c) {
    case '&':
      out += F("&amp;");
      break;
    case '<':
      out += F("&lt;");
      break;
    case '>':
      out += F("&gt;");
      break;
    case '"':
      out += F("&quot;");
      break;
    default:
      out += c;
    }
  }
  return out;
}

// Shared by the settings and update pages.
const char PAGE_STYLE[] PROGMEM =
      "<style>"
      "body{font-family:sans-serif;font-size:18px;max-width:480px;"
      "margin:2em auto;padding:0 1em;}"
      "label{display:block;margin-top:1.2em;font-weight:bold;}"
      "input[type=text],input[type=number]{width:100%;font-size:18px;"
      "padding:0.5em;box-sizing:border-box;margin-top:0.3em;}"
      "input[type=checkbox]{width:1.3em;height:1.3em;vertical-align:middle;}"
      "select{width:100%;font-size:18px;padding:0.5em;box-sizing:border-box;"
      "margin-top:0.3em;}"
      ".checkrow{margin-top:1.2em;}"
      ".checkrow label{display:inline;font-weight:bold;}"
      ".hourrow{display:flex;gap:1em;}"
      ".hourrow>div{flex:1;}"
      "button{margin-top:1.5em;font-size:18px;padding:0.6em 1.4em;}"
      ".note{color:#555;font-size:14px;margin-top:2em;}"
      ".hint{color:#555;font-size:14px;margin:0.3em 0 0;}"
      "h2{margin-top:2em;font-size:16px;border-top:1px solid #ccc;"
      "padding-top:1em;}"
      ".error{color:#b00;font-weight:bold;}"
      ".place{font-size:20px;font-weight:bold;margin:1em 0 0.5em;}"
      ".place.bad{color:#b00;}"
      ".map{width:100%;aspect-ratio:4/3;border:1px solid #999;}"
      "</style>";

// Settings page only: as the Latitude/Longitude fields change, shows
// the place name (OpenStreetMap's Nominatim reverse geocoder) and a map
// with a pin (OpenStreetMap's embeddable map), so a swapped pair or a
// dropped minus sign reads as "Kazakhstan" before it's saved. Runs in
// the browser, which needs internet access for this part only -- the
// device itself never contacts OpenStreetMap, and the fields still work
// without it. Debounced so typing doesn't exceed Nominatim's 1
// request/second usage policy. Coordinates go into the URLs as parsed
// numbers and the place name in via textContent, never as raw HTML.
const char LOCATION_SCRIPT[] PROGMEM = R"JS(<script>
(function(){
var lat=document.getElementById('lat'),lon=document.getElementById('lon'),
place=document.getElementById('place'),map=document.getElementById('map'),
link=document.getElementById('maplink'),timer=0,seq=0;
function say(text,bad){place.textContent=text;place.className=bad?'place bad':'place';}
function update(){
  seq++;
  var a=parseFloat(lat.value),o=parseFloat(lon.value);
  if(!isFinite(a)||!isFinite(o)||a<-90||a>90||o<-180||o>180){
    say('Latitude must be -90 to 90 and longitude -180 to 180.',true);
    map.hidden=true;link.removeAttribute('href');return;}
  if(a===0&&o===0){
    say('No location set yet.',true);
    map.hidden=true;link.removeAttribute('href');return;}
  var d=0.05;
  map.hidden=false;
  map.src='https://www.openstreetmap.org/export/embed.html?bbox='+
    (o-d)+','+(a-d)+','+(o+d)+','+(a+d)+'&layer=mapnik&marker='+a+','+o;
  link.href='https://www.openstreetmap.org/?mlat='+a+'&mlon='+o+
    '#map=12/'+a+'/'+o;
  say('Looking up this location…');
  var mine=seq;
  fetch('https://nominatim.openstreetmap.org/reverse?format=jsonv2&zoom=10'+
    '&accept-language=en&lat='+a+'&lon='+o)
  .then(function(r){return r.json();})
  .then(function(j){
    if(mine!==seq)return;
    var ad=j.address||{};
    var town=ad.city||ad.town||ad.village||ad.hamlet||ad.municipality||ad.county;
    var parts=[town,ad.state,ad.country].filter(function(x){return x;});
    if(j.error||!parts.length)
      say('No town found here – it may be in the ocean. '+
        'Check the numbers (a missing minus sign is common).',true);
    else say('📍 '+parts.join(', '));
  })
  .catch(function(){if(mine===seq)say('Couldn’t look up the place name '+
    '(no internet?). Check the map below instead.');});
}
function later(){clearTimeout(timer);timer=setTimeout(update,1200);}
lat.addEventListener('input',later);lon.addEventListener('input',later);
update();
})();
</script>)JS";

// Shown on the panel next to the IP, so getting it takes physical
// access to the device. RTC_DATA_ATTR: the same password across
// deep-sleep wakes (so the screen stays accurate), a new one after a
// power-on or ESP.restart() -- including the one after an update.
// Empty until first use; esp_random() is the hardware RNG.
RTC_DATA_ATTR char webPassword[PASSWORD_LEN + 1] = "";

// No 0/O, 1/I/L: it gets read off a screen and typed on a phone.
constexpr char PASSWORD_CHARS[] = "ABCDEFGHJKMNPQRSTUVWXYZ23456789";

// Any user name is accepted -- the password is the only secret.
bool checkLogin() {
  if (server.authenticate([](HTTPAuthMethod, String, String[]) {
        return new String(password());
      }))
    return true;
  server.requestAuthentication(BASIC_AUTH, "reTerminal",
                               "Enter the password shown on the device.");
  return false;
}

// Blocks cross-site form posts (CSRF). After you log in, the browser
// keeps sending this device's password for the rest of its session --
// including on requests some *other* website's page triggers, like a
// hidden form posting firmware to http://<device-ip>/update. So the
// password check alone can't tell "you, on this page" from "a page you
// happen to have open". Browsers stamp every form POST with an Origin
// header naming the site that sent it, which a web page can't fake; it
// must match the address the request was sent to (Host). Older browsers
// that leave Origin off get the same check against Referer. A POST with
// neither is refused -- from curl, add -H "Origin: http://<device-ip>".
bool sameOrigin() {
  String host = server.hostHeader();
  if (host.isEmpty())
    return false;
  String expected = "http://" + host;
  if (server.hasHeader("Origin"))
    return server.header("Origin") == expected; // "null" fails, as it should
  String referer = server.header("Referer");
  return referer == expected || referer.startsWith(expected + "/");
}

void sendCrossSiteRefusal() {
  Serial.printf("Settings: refused cross-site POST (Origin \"%s\", Host "
                "\"%s\")\n",
                server.header("Origin").c_str(), server.hostHeader().c_str());
  server.send(403, "text/plain",
              "Refused: this form must be submitted from the device's own "
              "settings page.");
}

String pageHead(const __FlashStringHelper *title) {
  String html = F("<!doctype html><html><head><meta charset=utf-8>"
                  "<meta name=viewport content=\"width=device-width, "
                  "initial-scale=1\"><title>");
  html += title;
  html += F("</title>");
  html += FPSTR(PAGE_STYLE);
  html += F("</head><body>");
  return html;
}

void handleRoot() {
  if (!checkLogin())
    return;
  String html = pageHead(F("reTerminal Dashboard Settings"));
  html += F(
      "<h1>Dashboard Settings</h1>"
      "<form method=POST action=\"/\">"
      "<label for=key>weatherapi.com API key</label>"
      "<input type=text id=key name=key value=\"");
  html += htmlEscape(settings::weatherApiKey());
  html += F("\">"
            "<h2>Calendar</h2>"
            "<label for=ical>Calendar iCal URL</label>"
            "<input type=text id=ical name=ical value=\"");
  html += htmlEscape(settings::icalUrl());

  html += F("\">"
            "<div class=checkrow>"
            "<input type=checkbox id=us_holidays name=us_holidays");
  if (settings::includeHolidays())
    html += F(" checked");
  html += F("> <label for=us_holidays style=\"display:inline\">Include a "
            "holidays calendar</label></div>"
            "<label for=holiday_url>Holidays calendar URL</label>"
            "<input type=text id=holiday_url name=holiday_url value=\"");
  // Shown blank while it's still the compiled-in default, so the field
  // reads as "default" rather than as a long Google URL someone has to
  // recognize -- and saving the form doesn't pin that default into NVS.
  String holidayUrl = settings::holidaysUrl();
  if (holidayUrl != HOLIDAYS_URL)
    html += htmlEscape(holidayUrl);
  // Hint text comes from config.h, so editing the URLs there keeps the
  // page in sync. Names whichever of Apple/Google isn't the default.
  bool appleDefault = String(HOLIDAYS_URL) == APPLE_HOLIDAYS_URL;
  bool googleDefault = String(HOLIDAYS_URL) == GOOGLE_HOLIDAYS_URL;
  html += F("\" placeholder=\"");
  html += appleDefault    ? F("Apple US holidays (default)")
          : googleDefault ? F("Google US holidays (default)")
                          : F("Default holidays feed");
  html += F("\"><p class=hint>Leave empty for the default. ");
  if (!appleDefault) {
    html += F("Apple's: ");
    html += htmlEscape(APPLE_HOLIDAYS_URL);
    html += F(" ");
  }
  if (!googleDefault) {
    html += F("Google's: ");
    html += htmlEscape(GOOGLE_HOLIDAYS_URL);
  }
  html += F("</p>"
            "<div class=checkrow>"
            "<input type=checkbox id=show_empty name=show_empty");
  if (settings::showEmptyDays())
    html += F(" checked");
  html += F("> <label for=show_empty style=\"display:inline\">Show days "
            "with no events</label></div>"
            "<div class=checkrow>"
            "<input type=checkbox id=demo_events name=demo_events");
  if (settings::demoEvents())
    html += F(" checked");
  html += F("> <label for=demo_events style=\"display:inline\">Show demo "
            "events instead of my calendar</label></div>"
            "<p class=hint>Made-up events with no holidays and one empty "
            "day, to show what the schedule looks like.</p>"
            "<h2>Location</h2>"
            "<label for=lat>Latitude</label>"
            "<input type=number step=any id=lat name=lat value=\"");
  html += String(settings::latitude(), 6);
  html += F("\">"
            "<label for=lon>Longitude</label>"
            "<input type=number step=any id=lon name=lon value=\"");
  html += String(settings::longitude(), 6);

  // Filled in by LOCATION_SCRIPT, in the browser.
  html += F("\">"
            "<p id=place class=place aria-live=polite></p>"
            "<iframe id=map class=map title=\"Map of this location\" "
            "loading=lazy></iframe>"
            "<p class=hint><a id=maplink target=_blank rel=noopener>"
            "Open a larger map</a> &middot; Map &copy; OpenStreetMap "
            "contributors</p>"
            "<h2>Refresh &amp; quiet hours</h2>"
            "<label for=refresh>Refresh interval (minutes)</label>"
            "<input type=number min=1 max=1440 id=refresh name=refresh "
            "value=\"");
  html += String(settings::refreshMinutes());

  html += F("\">"
            "<div class=checkrow>"
            "<input type=checkbox id=screen_off name=screen_off");
  if (settings::screenOffEnabled())
    html += F(" checked");
  html += F("> <label for=screen_off style=\"display:inline\">Blank the "
            "screen overnight</label></div>"
            "<div class=hourrow><div>"
            "<label for=start>Start hour (0-23)</label>"
            "<input type=number min=0 max=23 id=start name=start value=\"");
  html += String(settings::screenOffStartHour());
  html += F("\"></div><div>"
            "<label for=end>End hour (0-23)</label>"
            "<input type=number min=0 max=23 id=end name=end value=\"");
  html += String(settings::screenOffEndHour());

  html += F("\"></div></div>"
            "<h2>Timezone</h2>"
            "<label for=tz>Time zone</label>"
            "<select id=tz name=tz>");
  String currentTz = settings::timezone();
  for (int i = 0; i < NUM_CITY_TIMEZONES; i++) {
    html += F("<option value=\"");
    html += CITY_TIMEZONES[i].tz;
    html += F("\"");
    if (currentTz == CITY_TIMEZONES[i].tz)
      html += F(" selected");
    html += F(">");
    html += CITY_TIMEZONES[i].label;
    html += F("</option>");
  }
  html += F("</select>"
            "<button type=submit>Save</button>"
            "</form>"
            "<p class=note>Changes take effect on the next scheduled "
            "refresh (or press KEY0 on the device to refresh now).</p>");
  html += F("<p class=note><a href=\"/update\">Firmware update</a></p>");
  html += FPSTR(LOCATION_SCRIPT);
  html += F("</body></html>");
  server.send(200, "text/html", html);
}

void handleSave() {
  if (!checkLogin())
    return;
  if (!sameOrigin()) {
    sendCrossSiteRefusal();
    return;
  }
  if (server.hasArg("key"))
    settings::setWeatherApiKey(server.arg("key"));
  if (server.hasArg("ical"))
    settings::setIcalUrl(server.arg("ical"));
  // Same reasoning as screen_off below: a checkbox's absence from the
  // POST body *is* "unchecked", so this runs unconditionally.
  settings::setIncludeHolidays(server.hasArg("us_holidays"));
  if (server.hasArg("holiday_url")) {
    String url = server.arg("holiday_url");
    url.trim();
    settings::setHolidaysUrl(url); // empty -> back to HOLIDAYS_URL
  }
  settings::setShowEmptyDays(server.hasArg("show_empty")); // checkbox
  settings::setDemoEvents(server.hasArg("demo_events"));   // checkbox
  if (server.hasArg("lat"))
    settings::setLatitude(server.arg("lat").toDouble());
  if (server.hasArg("lon"))
    settings::setLongitude(server.arg("lon").toDouble());
  if (server.hasArg("refresh"))
    settings::setRefreshMinutes(server.arg("refresh").toInt());
  // Unlike the fields above, the checkbox's own presence in the POST body
  // *is* its value -- browsers omit an unchecked checkbox entirely rather
  // than sending it as false, so (unlike `if (hasArg(...))` elsewhere in
  // this function) this must run unconditionally on every save or
  // unchecking it would never actually take effect.
  settings::setScreenOffEnabled(server.hasArg("screen_off"));
  if (server.hasArg("start"))
    settings::setScreenOffStartHour(server.arg("start").toInt());
  if (server.hasArg("end"))
    settings::setScreenOffEndHour(server.arg("end").toInt());
  if (server.hasArg("tz"))
    settings::setTimezone(server.arg("tz"));

  server.sendHeader("Location", "/");
  server.send(303); // redirect back to "/" so the form reloads with the
                     // saved values instead of risking a resubmit on refresh
}

// Per-upload state. WebServer calls handleUpdateUpload() repeatedly
// while the file streams in, then handleUpdateDone() once at the end.
bool updateAuthorized = false;
bool updateCrossSite = false; // logged in, but sameOrigin() failed
String updateError; // empty = no failure so far
String expectedSha256;
SHA256Builder updateHash;

bool isSha256Hex(const String &s) {
  if (s.length() != 64)
    return false;
  for (size_t i = 0; i < s.length(); i++)
    if (!isxdigit((unsigned char)s[i]))
      return false;
  return true;
}

void handleUpdatePage() {
  if (!checkLogin())
    return;

  String html = pageHead(F("reTerminal Firmware Update"));
  // The sha256 field has to come before the file field: browsers send
  // multipart fields in page order, and handleUpdateUpload() reads it
  // when the file starts arriving.
  html += F("<h1>Firmware Update</h1>"
            "<form method=POST action=\"/update\" "
            "enctype=\"multipart/form-data\">"
            "<label for=sha256>SHA-256 of the file</label>"
            "<input type=text id=sha256 name=sha256 required "
            "pattern=\"[0-9a-fA-F]{64}\" autocomplete=off>"
            "<p class=hint>From the build machine: <code>sha256sum "
            ".pio/build/reterminal_e1001/firmware.bin</code> (macOS: "
            "<code>shasum -a 256 ...</code>). The update is refused if "
            "the uploaded file doesn't match.</p>"
            "<label for=firmware>Firmware file (firmware.bin)</label>"
            "<input type=file id=firmware name=firmware accept=\".bin\" "
            "required style=\"margin-top:0.3em\">"
            "<button type=submit>Upload and install</button>"
            "</form>"
            "<p class=note>Takes about a minute. The device restarts "
            "when it's done. If anything goes wrong, the current "
            "firmware keeps running.</p>"
            "<p class=note><a href=\"/\">Back to settings</a></p>"
            "</body></html>");
  server.send(200, "text/html", html);
}

void handleUpdateUpload() {
  HTTPUpload &upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    updateError = "";
    // Checked here, not just in handleUpdateDone(): WebServer streams
    // the body into this callback before the route handler ever runs.
    updateAuthorized = server.authenticate(
        [](HTTPAuthMethod, String, String[]) { return new String(password()); });
    // Request headers are all parsed before the body streams in, so
    // Origin/Referer are already available here.
    updateCrossSite = updateAuthorized && !sameOrigin();
    if (updateCrossSite)
      updateAuthorized = false; // drain the upload without flashing it
    if (!updateAuthorized)
      return;
    expectedSha256 = server.arg("sha256");
    expectedSha256.trim();
    expectedSha256.toLowerCase();
    if (!isSha256Hex(expectedSha256)) {
      updateError = F("The SHA-256 must be 64 hex characters.");
      return;
    }
    Serial.printf("Firmware update: receiving %s\n", upload.filename.c_str());
    updateHash.begin();
    if (!Update.begin(UPDATE_SIZE_UNKNOWN))
      updateError = Update.errorString();
    return;
  }
  // Keep draining the upload after a failure, just don't act on it.
  if (!updateAuthorized || updateError.length())
    return;

  if (upload.status == UPLOAD_FILE_WRITE) {
    updateHash.add(upload.buf, upload.currentSize);
    if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
      updateError = Update.errorString();
      Update.abort();
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    updateHash.calculate();
    String actual = updateHash.toString();
    actual.toLowerCase();
    if (actual != expectedSha256) {
      // Nothing's been switched over yet -- abort() just discards the
      // half-written slot and the running firmware stays as it is.
      updateError = F("SHA-256 mismatch (file is corrupted, incomplete, "
                      "or not the one you meant). Got ");
      updateError += actual;
      Update.abort();
    } else if (!Update.end(true)) {
      // end() also has the bootloader check the image's own built-in
      // checksum/hash before switching to it.
      updateError = Update.errorString();
    } else {
      Serial.printf("Firmware update: %u bytes OK\n",
                    (unsigned)upload.totalSize);
    }
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    updateError = F("Upload was interrupted.");
    Update.abort();
  }
}

void handleUpdateDone() {
  // Checked again here, not only via the upload flags: a POST with no
  // file part never runs handleUpdateUpload() at all.
  if (!checkLogin()) {
    updateAuthorized = false;
    return;
  }
  if (updateCrossSite || !sameOrigin()) {
    updateAuthorized = updateCrossSite = false;
    sendCrossSiteRefusal();
    return;
  }
  // Logged in and same-site, but the upload callback never accepted a
  // file (the POST had no file part) -- report that, not a stale error
  // left over from an earlier attempt.
  if (!updateAuthorized)
    updateError = F("No firmware file was received.");
  updateAuthorized = false;
  // No file field at all means handleUpdateUpload() never ran.
  if (updateError.isEmpty() && !Update.isFinished())
    updateError = F("No firmware file was received.");

  String html = pageHead(F("reTerminal Firmware Update"));
  server.sendHeader("Connection", "close");
  if (updateError.length()) {
    Serial.printf("Firmware update failed: %s\n", updateError.c_str());
    html += F("<h1>Update failed</h1><p class=error>");
    html += htmlEscape(updateError);
    html += F("</p><p>The current firmware is still installed.</p>"
              "<p><a href=\"/update\">Try again</a></p></body></html>");
    server.send(400, "text/html", html);
    return;
  }
  html += F("<h1>Update installed</h1>"
            "<p>Restarting now. The dashboard redraws in about a minute, "
            "and this page will be back once it's reconnected.</p>"
            "</body></html>");
  server.send(200, "text/html", html);
  delay(500); // let the response go out before the radio drops
  ESP.restart();
}

} // namespace

void begin() {
  // WebServer only keeps request headers it's told to (plus
  // Authorization); sameOrigin() needs these two.
  static const char *headerKeys[] = {"Origin", "Referer"};
  server.collectHeaders(headerKeys, 2);
  server.on("/", HTTP_GET, handleRoot);
  server.on("/", HTTP_POST, handleSave);
  server.on("/update", HTTP_GET, handleUpdatePage);
  server.on("/update", HTTP_POST, handleUpdateDone, handleUpdateUpload);
  server.begin();
  Serial.printf("Settings page: http://%s/\n",
                WiFi.localIP().toString().c_str());
}

void handleClient() { server.handleClient(); }

const char *password() {
  if (webPassword[0] == '\0') {
    for (int i = 0; i < PASSWORD_LEN; i++)
      webPassword[i] =
          PASSWORD_CHARS[esp_random() % (sizeof(PASSWORD_CHARS) - 1)];
    webPassword[PASSWORD_LEN] = '\0';
  }
  return webPassword;
}

} // namespace settings_server
