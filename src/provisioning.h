// WiFi captive-portal provisioning (tzapu/WiFiManager), with the ePaper
// panel used to show the setup network's name and the portal's address
// while it's waiting to be configured.
//
// Connection order on boot:
//   1. include/secrets.h's WIFI_SSID/WIFI_PASSWORD, if set to something
//      other than the placeholder (kept for backward compatibility with
//      the compiled-in credentials this project used before captive
//      portal support existed).
//   2. Whatever credentials a previous captive-portal session saved --
//      this is the ESP32 WiFi stack's own NVS-persisted "last successful
//      network", not something this project stores itself.
//   3. Neither is set, OR step 2's saved network exists but fails to
//      connect (wrong password now, router replaced, etc.) -> opens an
//      unsecured "reTerminal-Setup" AP and a captive portal (the usual
//      phone/laptop "join this network, a setup page will pop up"
//      flow). This means power-cycling the device while its configured
//      network is unreachable already forces it back into setup mode on
//      its own, with no extra code or button needed -- confirmed
//      against WiFiManager's own autoConnect() source, not assumed. The
//      AP has no password: anyone in range can join it while it's open,
//      though they can only submit new WiFi credentials, not read the
//      device's existing ones. Worth knowing, not a reason to add a
//      password here -- a password on a setup network just moves the
//      "how do I tell the person the secret" problem up a level.
//
// What that boot-time fallback does NOT cover: a connection that
// succeeds at boot and then fails *later*, mid-operation, without a
// restart. main.cpp's ensureWiFi() handles that case instead -- see
// its comment and config.h's WIFI_FAILURE_RESTART_MINUTES.
#pragma once

#include <TFT_eSPI.h> // also brings in EPaper for this board's config

namespace provisioning {

// Tries the connection order above. Returns true if connected before
// returning (secrets.h or saved credentials worked). Returns false if
// the captive portal is now running (non-blocking) -- call process()
// every loop() iteration from then on and poll WiFi.status() to notice
// when it finishes.
//
// Takes the EPaper object itself, not just a TFT_eSPI&, because the
// internal callbacks need to call epaper.update() (not a TFT_eSPI
// method) to actually flush what they draw to the panel.
bool begin(EPaper &epaper);

// Services the running captive portal (DNS + HTTP). Cheap to call every
// loop() iteration even when not provisioning.
void process();

// Same connection order as begin()'s steps 1-2, but never falls back to
// the portal -- for waking from deep sleep (main.cpp), where a failed
// connection is usually a transient outage, not a reason to open a setup
// network nobody's looking at. Blocks up to timeoutMs per attempt.
bool reconnect(unsigned long timeoutMs);

// Manual "force setup mode now": erases the saved WiFi credentials and
// restarts. On the next boot, step 2 above has nothing to try, so the
// portal opens immediately rather than attempting (and waiting out the
// timeout on) a connection that's presumably not what's wanted right
// now. Mapped to a 10s hold of KEY2 in main.cpp (not a tap -- this isn't
// undoable by pressing it again, unlike KEY0/KEY1, so it's behind a
// deliberate hold instead of a single accidental press). Does not
// return.
void forgetWiFiAndRestart();

} // namespace provisioning
