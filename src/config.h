#pragma once

// ===== Board profile =====
// 1 = ESP32-S3-Touch-LCD-1.69 (with CST816 touch)
// 0 = ESP32-S3-LCD-1.69 (without touch)
// Keep this at 0 while debugging a black screen to avoid SPI/I2C pin conflicts.
#define BOARD_HAS_TOUCH 1

// LCD pins (Waveshare ESP32-S3-LCD-1.69 family)
#define PIN_LCD_MOSI 7
#define PIN_LCD_SCLK 6
#define PIN_LCD_CS   5
#define PIN_LCD_DC   4
#define PIN_LCD_RST  8
#define PIN_LCD_BL   15

// Touch pins (used only when BOARD_HAS_TOUCH = 1)
#define PIN_TOUCH_SDA 11
#define PIN_TOUCH_SCL 10
#define PIN_TOUCH_INT 14
#define PIN_TOUCH_RST 13
#define CST816T_ADDR  0x15

// Physical button for screen ON/OFF toggle (BOOT button on most ESP32-S3 boards).
#define PIN_BTN_SCREEN 0

// ===== WiFi =====
#define WIFI_SSID   "TechHouse"
#define WIFI_PASS   "laiaainagabba1982"

// ===== API =====
// No trailing slash. Use http:// or https://
#define API_BASE    "http://dash.gabba82.duckdns.org"

// Base64("asier:asier") = "YXNpZXI6YXNpZXI="
#define API_AUTH    "Basic YXNpZXI6YXNpZXI="

// ===== Machine selectors for System A / System B =====
// Match is attempted against id, name, hostname.
#define MACHINE_SELECTOR_A "112"
#define MACHINE_SELECTOR_B "12"
// Optional preferred NIC names for traffic (empty = auto-detect first active).
#define MACHINE_NET_IFACE_A "enp3s0"
#define MACHINE_NET_IFACE_B "eth0"
// Media server selector by id/name (empty = auto).
#define MEDIA_SERVER_SELECTOR "emby"

// ===== Serial diagnostics =====
#define DASH_DEBUG_SERIAL 1

// ===== Timezone (Spain: UTC+1 winter, UTC+2 summer) =====
#define TZ_GMT_OFFSET_SEC   3600
#define TZ_DAYLIGHT_SEC     3600

// ===== Refresh intervals (milliseconds) =====
#define REFRESH_SYSTEM      10000
#define REFRESH_CONTAINERS  15000
#define REFRESH_TORRENTS     5000
#define REFRESH_ROUTER      20000
