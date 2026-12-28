// Copy this file to secrets.h and fill it in. secrets.h is git-ignored. Never share it or commit it.
#pragma once

// --- required ---
#define WIFI_SSID   "your-phone-hotspot-name"    // 2.4 GHz works best on the ESP32-C3
#define WIFI_PASS   "your-hotspot-password"
#define NTFY_TOPIC  "khan-xxxxxxxxxxxxxxx"       // make it long and random: anyone who knows it can control the Buddy

// --- optional ---
#define GEMINI_KEY  ""                           // Google AI Studio key for ask: / AI notes. Use a NEW key with a low limit.
// #define LOC_TOKEN   "..."                     // Unwired Labs token (Wi-Fi positioning)
// #define OTA_PASS    "letters-and-numbers"     // enables wireless (OTA) updates
// #define DASH_PASS   "letters-and-numbers"     // enables the on-device web dashboard (user: khan) - experimental
// #define LOCK_PATTERN "SSL"                    // touch pattern: S = short tap, L = long press
