// Certificate checking for the device's outgoing HTTPS calls (weather and
// calendar feeds).
//
// Uses the root certificate list that ESP-IDF compiles into its mbedTLS
// library (CONFIG_MBEDTLS_CERTIFICATE_BUNDLE_DEFAULT_FULL -- Mozilla's
// trusted CA list, the same one Firefox uses). It ships with the
// platform/framework, so it's only refreshed -- including removal of any
// distrusted or compromised CA -- when the platform in platformio.ini is
// updated and the firmware rebuilt.
//
// A server whose certificate doesn't chain to one of those roots (a
// self-signed home server, or someone on the network impersonating the
// real server) now fails to connect instead of being silently trusted;
// HTTPClient reports that as a negative status (connection failed).
#pragma once

#include <WiFiClientSecure.h>

// Start/end of the embedded bundle (x509_crt_bundle.S in libmbedtls.a).
extern const uint8_t ca_bundle_start[] asm("_binary_x509_crt_bundle_start");
extern const uint8_t ca_bundle_end[] asm("_binary_x509_crt_bundle_end");

namespace tls {

inline void useTrustedRoots(WiFiClientSecure &client) {
  client.setCACertBundle(ca_bundle_start, ca_bundle_end - ca_bundle_start);
}

} // namespace tls
