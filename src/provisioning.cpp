// FS.h first, deliberately, before anything that pulls in TFT_eSPI.h:
// Seeed_GFX builds with SMOOTH_FONT, which makes it #define FS_NO_GLOBALS
// before its own #include <FS.h> -- that suppresses FS.h's `using
// fs::FS;` global alias, which WebServer.h (pulled in by WiFiManager.h
// below) needs unqualified. Since FS.h is header-guarded, including it
// here first (before FS_NO_GLOBALS is ever defined in this translation
// unit) locks in the global alias; TFT_eSPI.h's later include of the
// same file is then a no-op against the already-set guard. Drop this if
// a future Seeed_GFX stops defining FS_NO_GLOBALS -- it'll just be a
// harmless redundant include until then.
#include <FS.h>

#include "provisioning.h"

#include <Arduino.h> // ESP.restart()
#include <WiFi.h>
#include <WiFiManager.h>

#include "render.h"
#include "secrets.h"

namespace provisioning {
namespace {

constexpr const char *AP_NAME = "reTerminal-Setup";
constexpr unsigned long SECRETS_CONNECT_TIMEOUT_MS = 15000;
constexpr size_t AP_PASSWORD_BUFSZ = 33; // generous for a custom
                                          // SETUP_AP_PASSWORD; the
                                          // generated fallback always
                                          // fills exactly 8 + nul

WiFiManager wm;

bool secretsConfigured() {
  return strlen(WIFI_SSID) > 0 && strcmp(WIFI_SSID, "your-wifi-name") != 0;
}

// Fills `out` (size `len`, including the nul) with len-1 random
// uppercase letters. Letters-only/fixed-length keeps it easy to read
// off the panel and type on a phone -- this is a one-time setup
// password, not meant to be strong.
void randomLetters(char *out, size_t len) {
  for (size_t i = 0; i + 1 < len; i++) {
    out[i] = 'A' + random(26);
  }
  out[len - 1] = '\0';
}

// SETUP_AP_PASSWORD from secrets.h if set, else 8 random letters.
// `out` must be at least AP_PASSWORD_BUFSZ bytes.
void choosePassword(char *out) {
  if (strlen(SETUP_AP_PASSWORD) > 0) {
    strncpy(out, SETUP_AP_PASSWORD, AP_PASSWORD_BUFSZ - 1);
    out[AP_PASSWORD_BUFSZ - 1] = '\0';
    if (strlen(out) < 8) {
      // ESP32's soft AP silently refuses to start WPA2-secured below 8
      // chars -- better to say so now than have the AP mysteriously
      // come up open (or not at all) later.
      Serial.println("Warning: SETUP_AP_PASSWORD is shorter than 8 "
                      "characters; the setup AP may fail to start secured.");
    }
    return;
  }
  randomLetters(out, 9); // exactly 8 letters + nul, regardless of
                          // AP_PASSWORD_BUFSZ
}

bool waitForConnection(unsigned long timeoutMs) {
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < timeoutMs) {
    delay(250);
  }
  return WiFi.status() == WL_CONNECTED;
}

bool tryBlocking(const char *ssid, const char *password,
                  unsigned long timeoutMs) {
  WiFi.begin(ssid, password);
  return waitForConnection(timeoutMs);
}

} // namespace

bool begin(EPaper &epaper) {
  WiFi.mode(WIFI_STA);

  if (secretsConfigured()) {
    Serial.printf("Trying WiFi credentials from secrets.h (\"%s\")...\n",
                  WIFI_SSID);
    if (tryBlocking(WIFI_SSID, WIFI_PASSWORD, SECRETS_CONNECT_TIMEOUT_MS)) {
      Serial.printf("Connected via secrets.h, IP %s\n",
                    WiFi.localIP().toString().c_str());
      return true;
    }
    Serial.println(
        "secrets.h credentials didn't connect -- trying saved/portal.");
  }

  char apPassword[AP_PASSWORD_BUFSZ];
  choosePassword(apPassword);

  // Fires once the setup AP is already up (WiFiManager starts it before
  // calling this), so WiFi.softAPIP() is valid here. Captures
  // apPassword by value (not reference) -- it's a local that would
  // otherwise go out of scope the moment anything about this function's
  // own lifetime assumptions changed, and a copy of an 8-33 byte buffer
  // costs nothing.
  wm.setAPCallback([&epaper, apPassword](WiFiManager *mgr) {
    render::drawProvisioning(epaper, mgr->getConfigPortalSSID().c_str(),
                              apPassword, WiFi.softAPIP().toString().c_str());
    epaper.update();
  });
  // Fires right after the portal's form is submitted, before WiFiManager
  // applies the new credentials and (re)connects.
  wm.setSaveConfigCallback([&epaper]() {
    render::drawProvisioningSaving(epaper);
    epaper.update();
  });
  wm.setConfigPortalBlocking(false); // let loop() keep running (buttons,
                                      // the quiet-hours clock) while the
                                      // portal waits to be configured

  bool connected = wm.autoConnect(AP_NAME, apPassword);
  if (connected) {
    Serial.printf("Connected, IP %s\n", WiFi.localIP().toString().c_str());
  } else {
    Serial.printf("Config portal running: join \"%s\" (password \"%s\") to "
                  "set up WiFi.\n",
                  AP_NAME, apPassword);
  }
  return connected;
}

void process() { wm.process(); }

bool reconnect(unsigned long timeoutMs) {
  WiFi.mode(WIFI_STA);
  if (secretsConfigured())
    return tryBlocking(WIFI_SSID, WIFI_PASSWORD, timeoutMs);
  // No-arg begin() connects with the WiFi stack's own NVS-saved config --
  // whatever the portal last stored. (Not also tried after a failed
  // secrets.h attempt above: that attempt already overwrote the saved
  // config with the same credentials, so it'd just fail twice.)
  WiFi.begin();
  return waitForConnection(timeoutMs);
}

void forgetWiFiAndRestart() {
  Serial.println("Forgetting saved WiFi and restarting into setup mode...");
  wm.resetSettings();
  Serial.flush();
  delay(100); // let the line above actually reach the serial port before reset
  ESP.restart();
}

} // namespace provisioning
