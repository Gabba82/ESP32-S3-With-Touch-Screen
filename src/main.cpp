#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <LovyanGFX.hpp>
#include <Wire.h>
#include <time.h>
#include "config.h"

class LGFX : public lgfx::LGFX_Device {
    lgfx::Panel_ST7789 _panel;
    lgfx::Bus_SPI _bus;

public:
    LGFX() {
        {
            auto c = _bus.config();
            c.spi_host = SPI2_HOST;
            c.spi_mode = 0;
            c.freq_write = 16000000;
            c.freq_read = 8000000;
            c.spi_3wire = false;
            c.use_lock = true;
            c.dma_channel = SPI_DMA_CH_AUTO;
            c.pin_sclk = PIN_LCD_SCLK;
            c.pin_mosi = PIN_LCD_MOSI;
            c.pin_miso = -1;
            c.pin_dc = PIN_LCD_DC;
            _bus.config(c);
            _panel.setBus(&_bus);
        }
        {
            auto c = _panel.config();
            c.pin_cs = PIN_LCD_CS;
            c.pin_rst = PIN_LCD_RST;
            c.pin_busy = -1;
            c.memory_width = 240;
            c.memory_height = 320;
            c.panel_width = 240;
            c.panel_height = 280;
            c.offset_x = 0;
            c.offset_y = 20;
            c.offset_rotation = 0;
            c.invert = true;
            c.rgb_order = false;
            c.readable = false;
            c.bus_shared = false;
            _panel.config(c);
        }
        setPanel(&_panel);
    }
};

static LGFX lcd;

// High-contrast palette.
constexpr uint16_t C_BG = 0x0006;
constexpr uint16_t C_CARD = 0x10A3;
constexpr uint16_t C_LINE = 0x39E7;
constexpr uint16_t C_TEXT = 0xFFFF;
constexpr uint16_t C_DIM = 0xD69A;
constexpr uint16_t C_ACCENT = 0x05DF;
constexpr uint16_t C_GREEN = 0x07E0;
constexpr uint16_t C_YELLOW = 0xFFE0;
constexpr uint16_t C_RED = 0xF800;
constexpr uint16_t C_BAR_BG = 0x2124;
constexpr int SAFE_L = 16;
constexpr int SAFE_R = 224;

enum Page {
    PAGE_SYSTEM_A = 0,
    PAGE_SYSTEM_B = 1,
    PAGE_CONTAINERS = 2,
    PAGE_TORRENTS = 3,
    PAGE_EMBY = 4,
    PAGE_COUNT = 5
};

struct SystemData {
    float cpu = 0;
    float mem = 0;
    float temp = 0;
    float net_rx = 0;
    float net_tx = 0;
    uint64_t net_rx_bytes = 0;
    uint64_t net_tx_bytes = 0;
    char net_iface[16] = "";
    uint32_t uptime = 0;
    bool ok = false;
    char err[64] = "No data";
};

struct ContainerItem {
    char name[24];
    bool running;
};

struct ContainersData {
    ContainerItem list[64];
    int count = 0;
    int total_count = 0;
    int running = 0;
    bool ok = false;
    char err[64] = "No data";
};

struct TorrentItem {
    char name[28];
    float progress;
};

struct TorrentsData {
    TorrentItem items[24];
    int count = 0;
    int active = 0;
    float down_rate = 0;
    float up_rate = 0;
    bool ok = false;
    char err[64] = "No data";
};

struct RouterData {
    char hostname[32] = "Router";
    uint32_t uptime = 0;
    float mem_pct = 0;
    float load = 0;
    int clients = 0;
    bool ok = false;
    char err[64] = "No data";
};

struct EmbyData {
    char name[32] = "Emby";
    bool online = false;
    int active_sessions = 0;
    int transcoding = 0;
    int users_online = 0;
    float cpu = 0;
    float mem = 0;
    uint32_t uptime = 0;
    struct Viewer {
        char user[24];
        char title[44];
        bool transcoding;
        bool paused;
        float progress;
    } viewers[3];
    int viewers_count = 0;
    bool ok = false;
    char err[64] = "No data";
};

static SystemData sysA;
static SystemData sysB;
static ContainersData cont;
static TorrentsData torr;
static RouterData router;
static EmbyData emby;

static char machineIdA[64] = "";
static char machineIdB[64] = "";
static char machineNameA[32] = "Sistema A";
static char machineNameB[32] = "Sistema B";
static char torrentId[64] = "";
static char embyId[64] = "";

static int currentPage = PAGE_SYSTEM_A;
static uint32_t lastSystemAMs = 0;
static uint32_t lastSystemBMs = 0;
static uint32_t lastContainersMs = 0;
static uint32_t lastTorrentsMs = 0;
static uint32_t lastEmbyMs = 0;
static uint32_t lastPageMs = 0;
static uint32_t lastConfigTryMs = 0;
static uint32_t lastGestureMs = 0;
static uint32_t lastTouchPollMs = 0;
static uint32_t touchMutedUntilMs = 0;
static uint32_t lastTapMs = 0;
static uint32_t lastScreenBtnMs = 0;
static bool lastScreenBtnPressed = false;
static bool screenOn = true;
static int containersScroll = 0;
static int torrentsScroll = 0;

#define GEST_NONE  0x00
#define GEST_UP    0x01
#define GEST_DOWN  0x02
#define GEST_LEFT  0x03
#define GEST_RIGHT 0x04
#define TOUCH_POLL_MS 45
#define TOUCH_PAGE_COOLDOWN_MS 700
#define TOUCH_SCROLL_COOLDOWN_MS 200
#define TOUCH_FAIL_MUTE_MS 1000
#define TOUCH_TAP_COOLDOWN_MS 220
#define SCREEN_BTN_DEBOUNCE_MS 280

#if BOARD_HAS_TOUCH
void touchInit() {
    pinMode(PIN_TOUCH_RST, OUTPUT);
    pinMode(PIN_TOUCH_INT, INPUT_PULLUP);
    digitalWrite(PIN_TOUCH_RST, LOW);  delay(10);
    digitalWrite(PIN_TOUCH_RST, HIGH); delay(50);
    Wire.begin(PIN_TOUCH_SDA, PIN_TOUCH_SCL);
}

uint8_t touchRead() {
    uint32_t now = millis();
    if (now < touchMutedUntilMs) return GEST_NONE;
    if (now - lastTouchPollMs < TOUCH_POLL_MS) return GEST_NONE;
    lastTouchPollMs = now;

    // Read mostly on INT low, with a tiny grace window after gesture.
    bool shouldProbe = (digitalRead(PIN_TOUCH_INT) == LOW);
    if (!shouldProbe && (now - lastGestureMs > 140)) return GEST_NONE;

    Wire.beginTransmission(CST816T_ADDR);
    Wire.write(0x01); // gesture register
    int txRes = Wire.endTransmission(false);
    if (txRes != 0) {
        touchMutedUntilMs = now + TOUCH_FAIL_MUTE_MS;
        return GEST_NONE;
    }

    uint8_t g = GEST_NONE;
    uint8_t n = Wire.requestFrom((uint8_t)CST816T_ADDR, (uint8_t)1);
    if (n == 1 && Wire.available()) {
        g = Wire.read();
    } else {
        touchMutedUntilMs = now + TOUCH_FAIL_MUTE_MS;
        return GEST_NONE;
    }
    if (g > GEST_RIGHT) g = GEST_NONE;

    if (g != GEST_NONE) {
        // Drain likely duplicate event immediately after first read.
        delay(2);
        Wire.beginTransmission(CST816T_ADDR);
        Wire.write(0x01);
        if (Wire.endTransmission(false) == 0) {
            Wire.requestFrom((uint8_t)CST816T_ADDR, (uint8_t)1);
            if (Wire.available()) (void)Wire.read();
        }
    }
    return g;
}

bool touchReadPoint(int16_t& x, int16_t& y) {
    x = -1;
    y = -1;
    uint32_t now = millis();
    if (now < touchMutedUntilMs) return false;
    if (now - lastTouchPollMs < TOUCH_POLL_MS) return false;
    lastTouchPollMs = now;

    bool shouldProbe = (digitalRead(PIN_TOUCH_INT) == LOW);
    if (!shouldProbe && (now - lastTapMs > 120)) return false;

    Wire.beginTransmission(CST816T_ADDR);
    Wire.write(0x01);
    int txRes = Wire.endTransmission(false);
    if (txRes != 0) {
        touchMutedUntilMs = now + TOUCH_FAIL_MUTE_MS;
        return false;
    }

    uint8_t n = Wire.requestFrom((uint8_t)CST816T_ADDR, (uint8_t)6);
    if (n < 6) {
        touchMutedUntilMs = now + TOUCH_FAIL_MUTE_MS;
        return false;
    }

    uint8_t gesture = Wire.read();
    uint8_t fingers = Wire.read();
    uint8_t xh = Wire.read();
    uint8_t xl = Wire.read();
    uint8_t yh = Wire.read();
    uint8_t yl = Wire.read();
    (void)gesture;

    if ((fingers & 0x0F) == 0) return false;

    x = ((xh & 0x0F) << 8) | xl;
    y = ((yh & 0x0F) << 8) | yl;
    if (x < 0 || y < 0 || x > 239 || y > 279) return false;
    return true;
}

#endif

bool httpGet(const String& path, String& body) {
    if (WiFi.status() != WL_CONNECTED) return false;

    HTTPClient http;
    WiFiClientSecure secureClient;
    bool useHttps = String(API_BASE).startsWith("https");

    if (useHttps) {
        secureClient.setInsecure();
        http.begin(secureClient, String(API_BASE) + path);
    } else {
        http.begin(String(API_BASE) + path);
    }

    http.addHeader("Authorization", API_AUTH);
    http.setTimeout(7000);

    int code = http.GET();
    bool success = (code == 200);
    if (success) body = http.getString();
    http.end();
    return success;
}

static float normalizePercent(float v) {
    if (v > 0.0f && v <= 1.0f) return v * 100.0f;
    return v;
}

static bool tryReadNumber(JsonVariantConst v, float& out) {
    if (v.is<float>() || v.is<double>() || v.is<int>() || v.is<long>() || v.is<unsigned int>() || v.is<unsigned long>()) {
        out = v.as<float>();
        return true;
    }
    if (v.is<const char*>()) {
        const char* s = v.as<const char*>();
        if (s && *s) {
            out = (float)atof(s);
            return true;
        }
    }
    return false;
}

static bool tryReadAnyNumberInObject(JsonObjectConst obj, float& out) {
    for (JsonPairConst kv : obj) {
        JsonVariantConst val = kv.value();
        if (tryReadNumber(val, out)) return true;
        if (val.is<JsonObjectConst>() && tryReadAnyNumberInObject(val.as<JsonObjectConst>(), out)) return true;
    }
    return false;
}

static String lowerCopy(const char* s) {
    String x = s ? s : "";
    x.toLowerCase();
    return x;
}

static bool readIfaceRates(JsonVariantConst iface, float& rx, float& tx) {
    rx = 0.0f;
    tx = 0.0f;
    bool gotRx = tryReadNumber(iface["rx_rate"], rx) || tryReadNumber(iface["rx_bps"], rx) ||
                 tryReadNumber(iface["download_rate"], rx) || tryReadNumber(iface["in_rate"], rx);
    bool gotTx = tryReadNumber(iface["tx_rate"], tx) || tryReadNumber(iface["tx_bps"], tx) ||
                 tryReadNumber(iface["upload_rate"], tx) || tryReadNumber(iface["out_rate"], tx);
    if (!gotRx) {
        String s = String(iface["rx_rate"] | iface["rx_bps"] | iface["download_rate"] | iface["in_rate"] | "0");
        rx = s.toFloat();
        gotRx = (rx > 0.0f);
    }
    if (!gotTx) {
        String s = String(iface["tx_rate"] | iface["tx_bps"] | iface["upload_rate"] | iface["out_rate"] | "0");
        tx = s.toFloat();
        gotTx = (tx > 0.0f);
    }
    return gotRx || gotTx;
}

static void readIfaceBytes(JsonVariantConst iface, uint64_t& rxBytes, uint64_t& txBytes) {
    rxBytes = iface["rx_bytes"] | (uint64_t)0;
    txBytes = iface["tx_bytes"] | (uint64_t)0;
}

static bool isCandidateInterfaceName(const String& name) {
    const char* bad[] = {"lo", "veth", "virbr", "tun", "tap", "wg", "zt", "ifb"};
    for (const char* p : bad) {
        if (name.startsWith(p)) return false;
    }
    return true;
}

static bool findNumberByKeyContains(JsonVariantConst node, const char* needle, float& out, int depth = 0) {
    if (depth > 6) return false;
    String keyNeedle = lowerCopy(needle);
    if (node.is<JsonObjectConst>()) {
        JsonObjectConst obj = node.as<JsonObjectConst>();
        for (JsonPairConst kv : obj) {
            String k = lowerCopy(kv.key().c_str());
            JsonVariantConst v = kv.value();
            if (k.indexOf(keyNeedle) >= 0 && tryReadNumber(v, out)) return true;
            if (findNumberByKeyContains(v, needle, out, depth + 1)) return true;
        }
    } else if (node.is<JsonArrayConst>()) {
        for (JsonVariantConst v : node.as<JsonArrayConst>()) {
            if (findNumberByKeyContains(v, needle, out, depth + 1)) return true;
        }
    }
    return false;
}

static bool parseIfaceNumberFromRaw(const String& body, const char* iface, const char* key, float& out) {
    if (!iface || !*iface) return false;
    String needle = String("\"") + iface + "\":{";
    int p = body.indexOf(needle);
    if (p < 0) return false;
    int k = body.indexOf(String("\"") + key + "\":", p);
    if (k < 0) return false;
    k += String("\"").length() + String(key).length() + 2;
    int e = k;
    while (e < (int)body.length() && (isDigit(body[e]) || body[e] == '.' || body[e] == '-' || body[e] == '+')) e++;
    if (e <= k) return false;
    out = body.substring(k, e).toFloat();
    return true;
}

static bool parseIfaceUint64FromRaw(const String& body, const char* iface, const char* key, uint64_t& out) {
    if (!iface || !*iface) return false;
    String needle = String("\"") + iface + "\":{";
    int p = body.indexOf(needle);
    if (p < 0) return false;
    int k = body.indexOf(String("\"") + key + "\":", p);
    if (k < 0) return false;
    k += String("\"").length() + String(key).length() + 2;
    int e = k;
    while (e < (int)body.length() && isDigit(body[e])) e++;
    if (e <= k) return false;
    out = strtoull(body.substring(k, e).c_str(), nullptr, 10);
    return true;
}

static bool parseIfaceRateFromRaw(const String& body, const char* iface, const char* key, float& out) {
    return parseIfaceNumberFromRaw(body, iface, key, out);
}

String fmtUptime(uint32_t s) {
    uint32_t d = s / 86400;
    uint32_t h = (s % 86400) / 3600;
    uint32_t m = (s % 3600) / 60;
    char buf[24];
    if (d > 0) snprintf(buf, sizeof(buf), "%ud %02uh %02um", d, h, m);
    else snprintf(buf, sizeof(buf), "%02uh %02um", h, m);
    return String(buf);
}

String fmtSpeed(float bps) {
    if (bps < 1024) return String((int)bps) + " B/s";
    if (bps < 1024 * 1024) return String(bps / 1024.0f, 1) + " KB/s";
    return String(bps / 1024.0f / 1024.0f, 1) + " MB/s";
}

uint16_t metricColor(float v, float warn, float crit) {
    if (v >= crit) return C_RED;
    if (v >= warn) return C_YELLOW;
    return C_GREEN;
}

void drawBar(int x, int y, int w, int h, float pct, uint16_t col) {
    lcd.fillRoundRect(x, y, w, h, 2, C_BAR_BG);
    int fill = (int)(w * constrain(pct, 0, 100) / 100.0f);
    if (fill > 0) lcd.fillRoundRect(x, y, fill, h, 2, col);
}

void drawHeader(const char* title) {
    lcd.fillRect(0, 0, 240, 34, C_CARD);
    lcd.drawFastHLine(0, 33, 240, C_LINE);

    lcd.setTextSize(2);
    lcd.setTextColor(C_TEXT, C_CARD);
    lcd.setCursor(SAFE_L, 9);
    lcd.print(title);

    struct tm t;
    if (getLocalTime(&t, 10)) {
        char ts[6];
        snprintf(ts, sizeof(ts), "%02d:%02d", t.tm_hour, t.tm_min);
        lcd.setTextColor(C_DIM, C_CARD);
        lcd.setCursor(166, 9);
        lcd.print(ts);
    }
}

void drawPageDots() {
    int centerX = 120;
    int y = 268;
    int gap = 14;
    int r = 3;
    int startX = centerX - ((PAGE_COUNT - 1) * gap) / 2;

    for (int i = 0; i < PAGE_COUNT; i++) {
        uint16_t col = (i == currentPage) ? C_ACCENT : C_LINE;
        lcd.fillCircle(startX + i * gap, y, r, col);
    }

    // Touch navigation buttons (slightly smaller).
    lcd.drawRoundRect(14, 253, 74, 18, 6, C_LINE);
    lcd.fillTriangle(30, 262, 40, 257, 40, 267, C_DIM);
    lcd.drawFastHLine(48, 262, 28, C_DIM);

    lcd.drawRoundRect(152, 253, 74, 18, 6, C_LINE);
    lcd.fillTriangle(210, 262, 200, 257, 200, 267, C_DIM);
    lcd.drawFastHLine(164, 262, 28, C_DIM);
}

void drawNoData(const char* title, const char* err) {
    lcd.fillScreen(C_BG);
    drawHeader(title);

    lcd.setTextSize(2);
    lcd.setTextColor(C_RED, C_BG);
    lcd.setCursor(28, 120);
    lcd.print("Sin datos");

    lcd.setTextColor(C_DIM, C_BG);
    lcd.setTextSize(1);
    lcd.setCursor(SAFE_L, 150);
    lcd.print(err);

    drawPageDots();
}

bool loadConfigIds() {
    String body;
    if (!httpGet("/api/config", body)) return false;

    JsonDocument doc;
    if (deserializeJson(doc, body)) return false;

    if (doc["machines"].is<JsonArray>()) {
        JsonArray m = doc["machines"].as<JsonArray>();
        int idxA = -1;
        int idxB = -1;
        String selA = lowerCopy(MACHINE_SELECTOR_A);
        String selB = lowerCopy(MACHINE_SELECTOR_B);

        // Pass 1: exact matches.
        for (int i = 0; i < (int)m.size(); i++) {
            String id = lowerCopy(m[i]["id"] | "");
            String name = lowerCopy(m[i]["name"] | "");
            String host = lowerCopy(m[i]["hostname"] | "");

            if (idxA < 0 && selA.length() > 0 &&
                (id == selA || name == selA || host == selA)) {
                idxA = i;
            }
            if (idxB < 0 && selB.length() > 0 &&
                (id == selB || name == selB || host == selB)) {
                idxB = i;
            }
        }

        // Pass 2: partial matches only if exact not found.
        for (int i = 0; i < (int)m.size(); i++) {
            String id = lowerCopy(m[i]["id"] | "");
            String name = lowerCopy(m[i]["name"] | "");
            String host = lowerCopy(m[i]["hostname"] | "");
            if (idxA < 0 && selA.length() > 0 &&
                (id.indexOf(selA) >= 0 || name.indexOf(selA) >= 0 || host.indexOf(selA) >= 0)) {
                idxA = i;
            }
            if (idxB < 0 && selB.length() > 0 &&
                (id.indexOf(selB) >= 0 || name.indexOf(selB) >= 0 || host.indexOf(selB) >= 0)) {
                idxB = i;
            }
        }

        if (idxA < 0 && m.size() > 0) idxA = 0;
        if (idxB < 0 && m.size() > 1) idxB = (idxA == 0) ? 1 : 0;
        if (idxB == idxA && m.size() > 1) idxB = (idxA == 0) ? 1 : 0;

        if (idxA >= 0) {
            strlcpy(machineIdA, m[idxA]["id"] | "", sizeof(machineIdA));
            strlcpy(machineNameA, m[idxA]["name"] | m[idxA]["hostname"] | "Sistema A", sizeof(machineNameA));
        }
        if (idxB >= 0) {
            strlcpy(machineIdB, m[idxB]["id"] | "", sizeof(machineIdB));
            strlcpy(machineNameB, m[idxB]["name"] | m[idxB]["hostname"] | "Sistema B", sizeof(machineNameB));
        }
    }

    if (doc["torrent_clients"].is<JsonArray>() && doc["torrent_clients"].size() > 0) {
        strlcpy(torrentId, doc["torrent_clients"][0]["id"] | "", sizeof(torrentId));
    }

    if (doc["media_servers"].is<JsonArray>() && doc["media_servers"].size() > 0) {
        String mediaSel = lowerCopy(MEDIA_SERVER_SELECTOR);
        for (JsonVariant ms : doc["media_servers"].as<JsonArray>()) {
            String t = ms["type"] | "";
            t.toLowerCase();
            String id = lowerCopy(ms["id"] | "");
            String name = lowerCopy(ms["name"] | "");
            if (mediaSel.length() > 0 &&
                (id == mediaSel || name == mediaSel || id.indexOf(mediaSel) >= 0 || name.indexOf(mediaSel) >= 0)) {
                strlcpy(embyId, ms["id"] | "", sizeof(embyId));
                strlcpy(emby.name, ms["name"] | "Emby", sizeof(emby.name));
                break;
            }
            if (embyId[0] == '\0' && t == "emby") {
                strlcpy(embyId, ms["id"] | "", sizeof(embyId));
                strlcpy(emby.name, ms["name"] | "Emby", sizeof(emby.name));
            }
        }
    }

#if DASH_DEBUG_SERIAL
    Serial.printf("[CFG] A=%s (%s)  B=%s (%s)  T=%s  Emby=%s\n",
                  machineNameA, machineIdA, machineNameB, machineIdB, torrentId, embyId);
#endif
    return machineIdA[0] != '\0';
}

bool parseSystemBody(const String& body, SystemData& out, const char* preferredIface) {
    JsonDocument doc;
    if (deserializeJson(doc, body)) {
        out.ok = false;
        strlcpy(out.err, "System parse error", sizeof(out.err));
        return false;
    }

    // Some backends wrap metrics inside "data", "metrics" or "system".
    JsonVariantConst root = doc.as<JsonVariantConst>();
    if (doc["data"].is<JsonObject>()) root = doc["data"];
    else if (doc["metrics"].is<JsonObject>()) root = doc["metrics"];
    else if (doc["system"].is<JsonObject>()) root = doc["system"];

    bool haveCpu = false;
    bool haveMem = false;
    bool haveTemp = false;
    bool haveNet = false;

    float f = 0.0f;

    // CPU fallbacks
    if (tryReadNumber(root["cpu_usage"], f) || tryReadNumber(root["cpu"]["usage"], f) ||
        tryReadNumber(root["cpu"]["percent"], f) || tryReadNumber(root["cpu_percent"], f)) {
        out.cpu = normalizePercent(f);
        haveCpu = true;
    }

    // Memory fallbacks: total/used or direct percent
    uint64_t memTotal = root["memory"]["total"] | root["ram"]["total"] | root["mem_total"] | (uint64_t)0;
    uint64_t memUsed = root["memory"]["used"] | root["ram"]["used"] | root["mem_used"] | (uint64_t)0;
    if (memTotal > 0) {
        out.mem = 100.0f * (float)memUsed / (float)memTotal;
        haveMem = true;
    } else if (tryReadNumber(root["memory"]["percent"], f) || tryReadNumber(root["memory_usage"], f) ||
               tryReadNumber(root["ram"]["percent"], f) || tryReadNumber(root["mem"], f) ||
               tryReadNumber(root["mem_percent"], f)) {
        out.mem = normalizePercent(f);
        haveMem = true;
    }

    // Temperature fallbacks
    if (root["temperatures"].is<JsonArrayConst>()) {
        JsonArrayConst tempsArr = root["temperatures"].as<JsonArrayConst>();
        for (JsonVariantConst t : tempsArr) {
            if (tryReadNumber(t, f)) {
                out.temp = f;
                haveTemp = true;
                break;
            }
        }
    }
    if (!haveTemp && root["temperatures"].is<JsonObject>()) {
        JsonObjectConst temps = root["temperatures"].as<JsonObjectConst>();
        if (tryReadAnyNumberInObject(temps, f)) {
            out.temp = f;
            haveTemp = true;
        }
    }
    if (!haveTemp && (tryReadNumber(root["temperature"], f) || tryReadNumber(root["temp"], f) ||
                      tryReadNumber(root["cpu_temp"], f) || tryReadNumber(root["temperature_c"], f) ||
                      tryReadNumber(root["thermal"]["cpu_temp"], f) ||
                      findNumberByKeyContains(root, "temp", f))) {
        out.temp = f;
        haveTemp = true;
    }

    // Network fallbacks
    out.net_rx = 0;
    out.net_tx = 0;
    out.net_rx_bytes = 0;
    out.net_tx_bytes = 0;
    out.net_iface[0] = '\0';
    if (root["network"].is<JsonObject>() || root["interfaces"].is<JsonObject>()) {
        JsonObjectConst net = root["network"].as<JsonObjectConst>();
        if (!root["network"].is<JsonObject>()) {
            net = root["interfaces"].as<JsonObjectConst>();
        }

        String pref = lowerCopy(preferredIface);
        if (pref.length() > 0 && net[pref.c_str()].is<JsonObjectConst>()) {
            JsonVariantConst iface = net[pref.c_str()];
            float rx = 0.0f;
            float tx = 0.0f;
            if (readIfaceRates(iface, rx, tx)) {
                out.net_rx = rx;
                out.net_tx = tx;
                haveNet = true;
                uint64_t rxb = 0, txb = 0;
                readIfaceBytes(iface, rxb, txb);
                out.net_rx_bytes = rxb;
                out.net_tx_bytes = txb;
                strlcpy(out.net_iface, pref.c_str(), sizeof(out.net_iface));
            }
        }

        float bestRx = 0.0f;
        float bestTx = 0.0f;
        uint64_t bestRxBytes = 0;
        uint64_t bestTxBytes = 0;
        float bestScore = -1.0f;
        String bestName = "";
        for (JsonPairConst kv : net) {
            String ifName = kv.key().c_str();
            if (!isCandidateInterfaceName(ifName)) continue;
            JsonVariantConst iface = kv.value();
            float rx = 0.0f;
            float tx = 0.0f;
            if (readIfaceRates(iface, rx, tx)) {
                float score = rx + tx;
                uint64_t rxb = 0, txb = 0;
                readIfaceBytes(iface, rxb, txb);
                if (score <= 0.0f) score = (float)((rxb + txb) / 1024.0); // tie-break with cumulative traffic
                // Prefer non-zero traffic; if all are zero, keep first available.
                if (score > bestScore) {
                    bestScore = score;
                    bestRx = rx;
                    bestTx = tx;
                    bestRxBytes = rxb;
                    bestTxBytes = txb;
                    bestName = ifName;
                }
            }
        }
        if (!haveNet && bestScore >= 0.0f) {
            out.net_rx = bestRx;
            out.net_tx = bestTx;
            haveNet = true;
            out.net_rx_bytes = bestRxBytes;
            out.net_tx_bytes = bestTxBytes;
            strlcpy(out.net_iface, bestName.c_str(), sizeof(out.net_iface));
        }
    }
    if (!haveNet) {
        float rx = 0.0f;
        float tx = 0.0f;
        bool gotRx = tryReadNumber(root["rx_rate"], rx) || tryReadNumber(root["network_rx"], rx);
        bool gotTx = tryReadNumber(root["tx_rate"], tx) || tryReadNumber(root["network_tx"], tx);
        if (gotRx || gotTx) {
            out.net_rx = rx;
            out.net_tx = tx;
            haveNet = true;
        }
    }

    out.uptime = root["uptime"] | root["uptime_seconds"] | root["uptime_sec"] |
                 root["stats"]["uptime"] | root["system"]["uptime"] |
                 root["uptime_s"] | root["up_seconds"] | doc["uptime"] | 0;
    if (out.uptime == 0 && findNumberByKeyContains(root, "uptime", f)) {
        out.uptime = (uint32_t)f;
    }

    // Mark as valid if at least CPU or RAM was extracted.
    out.ok = haveCpu || haveMem;
    if (!out.ok) {
        strlcpy(out.err, "System format unknown", sizeof(out.err));
        Serial.println("[WARN] System payload parsed but missing cpu/mem fields");
        Serial.println(body.substring(0, 220));
        return false;
    }

    if (!haveTemp || !haveNet) {
        strlcpy(out.err, "Partial metrics (temp/net fallback)", sizeof(out.err));
    } else {
        strlcpy(out.err, "OK", sizeof(out.err));
    }
#if DASH_DEBUG_SERIAL
    Serial.printf("[SYSPARSE] cpu=%.1f mem=%.1f temp=%.1f rx=%.1f tx=%.1f up=%lu iface=%s bytes=%llu/%llu\n",
                  out.cpu, out.mem, out.temp, out.net_rx, out.net_tx, (unsigned long)out.uptime, out.net_iface,
                  (unsigned long long)out.net_rx_bytes, (unsigned long long)out.net_tx_bytes);
#endif
    return true;
}

void fetchSystemFor(const char* id, const char* preferredIface, SystemData& out, const char* missMsg) {
    if (id[0] == '\0') {
        out.ok = false;
        strlcpy(out.err, missMsg, sizeof(out.err));
        return;
    }

    String body;
    if (!httpGet(String("/api/system/") + id, body)) {
        out.ok = false;
        strlcpy(out.err, "API /system failed", sizeof(out.err));
        return;
    }
#if DASH_DEBUG_SERIAL
    Serial.printf("[SYS] id=%s len=%u\n", id, (unsigned)body.length());
    Serial.println(body.substring(0, 220));
#endif
    parseSystemBody(body, out, preferredIface);

    // Strong fallback: force direct parse from preferred iface in raw JSON.
    const char* ifaceTry = nullptr;
    if (preferredIface && preferredIface[0] != '\0') ifaceTry = preferredIface;
    else if (out.net_iface[0] != '\0') ifaceTry = out.net_iface;
    if (ifaceTry) {
        float rx = 0.0f, tx = 0.0f;
        bool gotRx = parseIfaceRateFromRaw(body, ifaceTry, "rx_rate", rx);
        bool gotTx = parseIfaceRateFromRaw(body, ifaceTry, "tx_rate", tx);
        if (gotRx || gotTx) {
            if (gotRx) out.net_rx = rx;
            if (gotTx) out.net_tx = tx;
            strlcpy(out.net_iface, ifaceTry, sizeof(out.net_iface));
        }

        uint64_t rxb = 0, txb = 0;
        bool gotRxb = parseIfaceUint64FromRaw(body, ifaceTry, "rx_bytes", rxb);
        bool gotTxb = parseIfaceUint64FromRaw(body, ifaceTry, "tx_bytes", txb);
        if (gotRxb || gotTxb) {
            if (gotRxb) out.net_rx_bytes = rxb;
            if (gotTxb) out.net_tx_bytes = txb;
            if (out.net_iface[0] == '\0') strlcpy(out.net_iface, ifaceTry, sizeof(out.net_iface));
        }
    }

    // Byte-delta fallback for real-time rates when API rates are missing/zero.
    struct NetPrev { uint64_t rx = 0; uint64_t tx = 0; uint32_t ts = 0; char iface[16] = ""; bool valid = false; };
    static NetPrev prevA, prevB;
    NetPrev* prev = nullptr;
    if (strcmp(id, machineIdA) == 0) prev = &prevA;
    else if (strcmp(id, machineIdB) == 0) prev = &prevB;

    if (prev) {
        uint32_t now = millis();
        if (prev->valid && strcmp(prev->iface, out.net_iface) == 0 && now > prev->ts) {
            float dt = (float)(now - prev->ts) / 1000.0f;
            if (dt > 0.0f) {
                if (out.net_rx_bytes >= prev->rx) {
                    float calcRx = (float)(out.net_rx_bytes - prev->rx) / dt;
                    if (calcRx > 0.0f) out.net_rx = calcRx;
                }
                if (out.net_tx_bytes >= prev->tx) {
                    float calcTx = (float)(out.net_tx_bytes - prev->tx) / dt;
                    if (calcTx > 0.0f) out.net_tx = calcTx;
                }
            }
        }
        prev->rx = out.net_rx_bytes;
        prev->tx = out.net_tx_bytes;
        prev->ts = now;
        strlcpy(prev->iface, out.net_iface, sizeof(prev->iface));
        prev->valid = true;
    }
}

void fetchContainers() {
    if (machineIdA[0] == '\0') {
        cont.ok = false;
        strlcpy(cont.err, "Machine A ID missing", sizeof(cont.err));
        return;
    }
    cont.count = 0;
    cont.total_count = 0;
    cont.running = 0;

    auto appendFromMachine = [&](const char* machineId, const char* prefix) -> bool {
        if (machineId[0] == '\0') return true;
        String body;
        if (!httpGet(String("/api/containers/") + machineId, body)) return false;

        JsonDocument doc;
        if (deserializeJson(doc, body)) return false;

        JsonArray arr;
        if (doc.is<JsonArray>()) arr = doc.as<JsonArray>();
        else if (doc["containers"].is<JsonArray>()) arr = doc["containers"].as<JsonArray>();
        else if (doc["items"].is<JsonArray>()) arr = doc["items"].as<JsonArray>();
        else return false;

        cont.total_count += (int)arr.size();
        for (JsonVariant item : arr) {
            String st = item["status"] | item["state"] | "";
            st.toLowerCase();
            bool runningFlag = item["running"] | false;
            bool isRunning = runningFlag || st == "running" || st == "up" ||
                             st.indexOf("running") >= 0 || st.indexOf("up") >= 0 || st.indexOf("healthy") >= 0;
            if (isRunning) cont.running++;

            if (cont.count < 64) {
                String name = String(prefix) + (item["name"] | item["container_name"] | item["service"] | "?");
                strlcpy(cont.list[cont.count].name, name.c_str(), sizeof(cont.list[cont.count].name));
                cont.list[cont.count].running = isRunning;
                cont.count++;
            }
        }
        return true;
    };

    bool okA = appendFromMachine(machineIdA, "A:");
    bool okB = appendFromMachine(machineIdB, "B:");

    if (!okA && !okB) {
        cont.ok = false;
        strlcpy(cont.err, "API /containers failed", sizeof(cont.err));
        return;
    }

    cont.ok = true;
    if (cont.total_count == 0) strlcpy(cont.err, "Sin contenedores", sizeof(cont.err));
    else strlcpy(cont.err, "OK", sizeof(cont.err));
}

void fetchTorrents() {
    if (torrentId[0] == '\0') {
        torr.ok = false;
        strlcpy(torr.err, "Torrent ID missing", sizeof(torr.err));
        return;
    }

    String body;
    if (!httpGet(String("/api/torrents/") + torrentId, body)) {
        torr.ok = false;
        strlcpy(torr.err, "API /torrents failed", sizeof(torr.err));
        return;
    }

    JsonDocument doc;
    if (deserializeJson(doc, body)) {
        torr.ok = false;
        strlcpy(torr.err, "Torrents parse error", sizeof(torr.err));
        return;
    }

    torr.down_rate = doc["stats"]["down_rate"] | 0.0f;
    torr.up_rate = doc["stats"]["up_rate"] | 0.0f;
    torr.active = 0;
    torr.count = 0;

    if (doc["torrents"].is<JsonArray>()) {
        for (JsonVariant t : doc["torrents"].as<JsonArray>()) {
            String st = t["status"] | "";
            if (st == "downloading" || st == "seeding") torr.active++;
            if (torr.count < 24) {
                strlcpy(torr.items[torr.count].name, t["name"] | "?", sizeof(torr.items[torr.count].name));
                torr.items[torr.count].progress = t["progress"] | 0.0f;
                torr.count++;
            }
        }
    }

    torr.ok = true;
    strlcpy(torr.err, "OK", sizeof(torr.err));
}

void fetchRouter() {
    String body;
    if (!httpGet("/api/router/status", body)) {
        router.ok = false;
        strlcpy(router.err, "API /router/status failed", sizeof(router.err));
        return;
    }

    JsonDocument doc;
    if (deserializeJson(doc, body)) {
        router.ok = false;
        strlcpy(router.err, "Router parse error", sizeof(router.err));
        return;
    }

    strlcpy(router.hostname, doc["hostname"] | "Router", sizeof(router.hostname));
    router.uptime = doc["uptime"] | 0;
    router.load = doc["load"][0] | 0.0f;

    uint64_t total = doc["memory"]["total"] | (uint64_t)1;
    uint64_t avail = doc["memory"]["available"] | (uint64_t)0;
    router.mem_pct = 100.0f * (float)(total - avail) / (float)max((uint64_t)1, total);

    router.clients = 0;
    String w;
    if (httpGet("/api/router/wireless", w)) {
        JsonDocument wd;
        if (!deserializeJson(wd, w) && wd.is<JsonArray>()) {
            for (JsonVariant iface : wd.as<JsonArray>()) {
                if (iface["clients"].is<JsonArray>()) {
                    router.clients += iface["clients"].as<JsonArray>().size();
                }
            }
        }
    }

    router.ok = true;
    strlcpy(router.err, "OK", sizeof(router.err));
}

void fetchEmby() {
    if (embyId[0] == '\0') {
        emby.ok = false;
        strlcpy(emby.err, "Emby ID missing in /api/config", sizeof(emby.err));
        return;
    }

    String infoBody;
    String sessBody;
    bool okInfo = httpGet(String("/api/media/") + embyId + "/info", infoBody);
    bool okSess = httpGet(String("/api/media/") + embyId + "/sessions", sessBody);

#if DASH_DEBUG_SERIAL
    Serial.printf("[EMBY] id=%s info=%s sessions=%s\n", embyId, okInfo ? "OK" : "FAIL", okSess ? "OK" : "FAIL");
    if (okInfo) Serial.println(infoBody.substring(0, 220));
    if (okSess) Serial.println(sessBody.substring(0, 220));
#endif

    if (!okInfo && !okSess) {
        emby.ok = false;
        strlcpy(emby.err, "API /media/{id}/info|sessions failed", sizeof(emby.err));
        return;
    }

    emby.active_sessions = 0;
    emby.transcoding = 0;
    emby.users_online = 0;
    emby.cpu = 0;
    emby.mem = 0;
    emby.uptime = 0;
    emby.viewers_count = 0;

    if (okInfo) {
        JsonDocument infoDoc;
        if (!deserializeJson(infoDoc, infoBody)) {
            strlcpy(emby.name, infoDoc["server_name"] | infoDoc["name"] | emby.name, sizeof(emby.name));
            emby.online = true;
            emby.uptime = infoDoc["uptime"] | infoDoc["uptime_seconds"] | 0;
            emby.cpu = infoDoc["cpu_usage"] | infoDoc["cpu"] | 0.0f;
            emby.mem = infoDoc["memory_usage"] | infoDoc["mem"] | 0.0f;
        }
    }

    if (okSess) {
        JsonDocument sessDoc;
        if (!deserializeJson(sessDoc, sessBody) && sessDoc["sessions"].is<JsonArrayConst>()) {
            JsonArrayConst sessions = sessDoc["sessions"].as<JsonArrayConst>();
            emby.active_sessions = sessions.size();
            emby.online = true;

            String users[16];
            int userCount = 0;
            for (JsonVariantConst s : sessions) {
                bool transcoding = s["transcoding"] | false;
                if (!transcoding) {
                    String p = s["play_method"] | "";
                    p.toLowerCase();
                    transcoding = (p.indexOf("trans") >= 0);
                }
                if (transcoding) emby.transcoding++;

                String user = s["user"] | "";
                if (user.length() > 0) {
                    bool exists = false;
                    for (int i = 0; i < userCount; i++) {
                        if (users[i] == user) { exists = true; break; }
                    }
                    if (!exists && userCount < 16) users[userCount++] = user;
                }

                if (emby.viewers_count < 3) {
                    auto& v = emby.viewers[emby.viewers_count++];
                    strlcpy(v.user, user.length() ? user.c_str() : "Unknown", sizeof(v.user));
                    String series = s["series"] | "";
                    String title = s["title"] | "";
                    String finalTitle = (series.length() > 0) ? (series + " - " + title) : title;
                    strlcpy(v.title, finalTitle.c_str(), sizeof(v.title));
                    v.transcoding = transcoding;
                    v.paused = s["paused"] | false;
                    v.progress = s["progress"] | 0.0f;
                }
            }
            emby.users_online = userCount;
        }
    }

    emby.ok = true;
    strlcpy(emby.err, "OK", sizeof(emby.err));
}

void drawSystemPage(const char* title, const SystemData& s) {
    if (!s.ok) {
        drawNoData(title, s.err);
        return;
    }

    lcd.fillScreen(C_BG);
    drawHeader(title);

    lcd.setTextSize(2);
    lcd.setTextColor(C_DIM, C_BG);
    lcd.setCursor(SAFE_L, 48);
    lcd.print("CPU");
    lcd.setTextColor(metricColor(s.cpu, 70, 85), C_BG);
    lcd.setCursor(158, 48);
    lcd.printf("%.0f%%", s.cpu);
    drawBar(SAFE_L, 68, 208, 8, s.cpu, metricColor(s.cpu, 70, 85));

    lcd.setTextColor(C_DIM, C_BG);
    lcd.setCursor(SAFE_L, 90);
    lcd.print("RAM");
    lcd.setTextColor(metricColor(s.mem, 70, 85), C_BG);
    lcd.setCursor(158, 90);
    lcd.printf("%.0f%%", s.mem);
    drawBar(SAFE_L, 110, 208, 8, s.mem, metricColor(s.mem, 70, 85));

    lcd.setTextColor(C_DIM, C_BG);
    lcd.setCursor(SAFE_L, 134);
    lcd.print("TEMP");
    lcd.setTextColor((s.temp > 0.0f) ? metricColor(s.temp, 55, 70) : C_DIM, C_BG);
    lcd.setCursor(152, 134);
    if (s.temp > 0.0f) lcd.printf("%.1f C", s.temp);
    else lcd.print("--");

    lcd.setTextColor(C_DIM, C_BG);
    lcd.setCursor(SAFE_L, 160);
    lcd.print("UPTIME");
    lcd.setTextColor(C_TEXT, C_BG);
    lcd.setCursor(96, 160);
    if (s.uptime > 0) lcd.print(fmtUptime(s.uptime));
    else lcd.print("--");

    lcd.drawFastHLine(SAFE_L, 188, 208, C_LINE);

    lcd.setTextColor(C_GREEN, C_BG);
    lcd.setCursor(SAFE_L, 204);
    lcd.print("DOWN ");
    lcd.setTextColor(C_TEXT, C_BG);
    if (s.net_rx > 0.0f) lcd.print(fmtSpeed(s.net_rx));
    else lcd.print("--");

    lcd.setTextColor(C_ACCENT, C_BG);
    lcd.setCursor(SAFE_L, 226);
    lcd.print("UP   ");
    lcd.setTextColor(C_TEXT, C_BG);
    if (s.net_tx > 0.0f) lcd.print(fmtSpeed(s.net_tx));
    else lcd.print("--");

    drawPageDots();
}

void drawContainersPage() {
    if (!cont.ok) {
        drawNoData("Contenedores", cont.err);
        return;
    }

    lcd.fillScreen(C_BG);
    drawHeader("Contenedores");

    lcd.setTextSize(2);
    lcd.setTextColor(C_DIM, C_BG);
    lcd.setCursor(SAFE_L, 48);
    lcd.print("Activos:");
    lcd.setTextColor((cont.running == cont.total_count) ? C_GREEN : C_YELLOW, C_BG);
    lcd.setCursor(112, 48);
    lcd.printf("%d/%d", cont.running, cont.total_count);

    lcd.drawFastHLine(SAFE_L, 72, 208, C_LINE);

    if (cont.total_count == 0) {
        lcd.setTextSize(2);
        lcd.setTextColor(C_DIM, C_BG);
        lcd.setCursor(24, 130);
        lcd.print("0 contenedores");
        drawPageDots();
        return;
    }

    int maxVisible = 9;
    int maxScroll = max(0, cont.count - maxVisible);
    containersScroll = constrain(containersScroll, 0, maxScroll);
    int start = containersScroll;

    int y = 82;
    for (int i = start; i < cont.count && i < start + maxVisible; i++) {
        uint16_t dot = cont.list[i].running ? C_GREEN : C_RED;
        uint16_t text = cont.list[i].running ? C_TEXT : C_DIM;
        lcd.fillCircle(14, y + 6, 5, dot);
        lcd.setTextColor(text, C_BG);
        lcd.setTextSize(1);
        lcd.setCursor(26, y + 2);
        lcd.print(cont.list[i].name);
        y += 20;
    }

    if (maxScroll > 0) {
        lcd.setTextColor(C_DIM, C_BG);
        lcd.setTextSize(1);
        lcd.setCursor(182, 48);
        lcd.printf("%d/%d", start + 1, cont.count);
    }

    drawPageDots();
}

void drawTorrentsPage() {
    if (!torr.ok) {
        drawNoData("Torrents", torr.err);
        return;
    }

    lcd.fillScreen(C_BG);
    drawHeader("Torrents");

    lcd.setTextSize(2);
    lcd.setTextColor(C_GREEN, C_BG);
    lcd.setCursor(SAFE_L, 48);
    lcd.print("DOWN");
    lcd.setTextColor(C_TEXT, C_BG);
    lcd.setCursor(84, 48);
    lcd.print(fmtSpeed(torr.down_rate));

    lcd.setTextColor(C_ACCENT, C_BG);
    lcd.setCursor(SAFE_L, 72);
    lcd.print("UP  ");
    lcd.setTextColor(C_TEXT, C_BG);
    lcd.setCursor(84, 72);
    lcd.print(fmtSpeed(torr.up_rate));

    lcd.setTextColor(C_DIM, C_BG);
    lcd.setCursor(SAFE_L, 96);
    lcd.printf("Activos: %d", torr.active);

    lcd.drawFastHLine(SAFE_L, 118, 208, C_LINE);

    int maxVisible = 4;
    int maxScroll = max(0, torr.count - maxVisible);
    torrentsScroll = constrain(torrentsScroll, 0, maxScroll);
    int start = torrentsScroll;

    int y = 126;
    for (int i = start; i < torr.count && i < start + maxVisible; i++) {
        lcd.setTextColor(C_TEXT, C_BG);
        lcd.setTextSize(1);
        lcd.setCursor(SAFE_L, y);
        lcd.print(torr.items[i].name);

        drawBar(SAFE_L, y + 12, 182, 7, torr.items[i].progress, C_ACCENT);
        lcd.setTextColor(C_DIM, C_BG);
        lcd.setCursor(202, y + 11);
        lcd.printf("%.0f", torr.items[i].progress);

        y += 28;
    }

    if (maxScroll > 0) {
        lcd.setTextColor(C_DIM, C_BG);
        lcd.setTextSize(1);
        lcd.setCursor(182, 96);
        lcd.printf("%d/%d", start + 1, torr.count);
    }

    drawPageDots();
}

void drawRouterPage() {
    if (!router.ok) {
        drawNoData("Router", router.err);
        return;
    }

    lcd.fillScreen(C_BG);
    drawHeader("Router");

    lcd.setTextSize(2);
    lcd.setTextColor(C_TEXT, C_BG);
    lcd.setCursor(SAFE_L, 48);
    lcd.print(router.hostname);

    lcd.setTextColor(C_DIM, C_BG);
    lcd.setCursor(SAFE_L, 74);
    lcd.print("Uptime:");
    lcd.setTextColor(C_TEXT, C_BG);
    lcd.setCursor(92, 74);
    lcd.print(fmtUptime(router.uptime));

    lcd.setTextColor(C_DIM, C_BG);
    lcd.setCursor(SAFE_L, 100);
    lcd.print("WiFi clients:");
    lcd.setTextColor(C_ACCENT, C_BG);
    lcd.setCursor(152, 100);
    lcd.printf("%d", router.clients);

    lcd.drawFastHLine(SAFE_L, 124, 208, C_LINE);

    uint16_t memCol = metricColor(router.mem_pct, 70, 85);
    lcd.setTextColor(C_DIM, C_BG);
    lcd.setCursor(SAFE_L, 140);
    lcd.print("RAM");
    lcd.setTextColor(memCol, C_BG);
    lcd.setCursor(158, 140);
    lcd.printf("%.0f%%", router.mem_pct);
    drawBar(SAFE_L, 160, 208, 8, router.mem_pct, memCol);

    uint16_t loadCol = (router.load > 2.0f) ? C_RED : (router.load > 1.0f) ? C_YELLOW : C_GREEN;
    lcd.setTextColor(C_DIM, C_BG);
    lcd.setCursor(SAFE_L, 186);
    lcd.print("Load avg:");
    lcd.setTextColor(loadCol, C_BG);
    lcd.setCursor(120, 186);
    lcd.printf("%.2f", router.load);

    drawPageDots();
}

void drawEmbyPage() {
    if (!emby.ok) {
        drawNoData("Media: Emby", emby.err);
        return;
    }

    lcd.fillScreen(C_BG);
    drawHeader("Media: Emby");

    lcd.setTextSize(2);
    lcd.setTextColor(C_TEXT, C_BG);
    lcd.setCursor(SAFE_L, 48);
    lcd.print(emby.name);

    lcd.setTextColor(C_DIM, C_BG);
    lcd.setCursor(SAFE_L, 70);
    lcd.print("Estado:");
    lcd.setTextColor(emby.online ? C_GREEN : C_RED, C_BG);
    lcd.setCursor(100, 70);
    lcd.print(emby.online ? "ONLINE" : "OFFLINE");

    lcd.setTextColor(C_DIM, C_BG);
    lcd.setCursor(SAFE_L, 90);
    lcd.print("Sesiones:");
    lcd.setTextColor(C_TEXT, C_BG);
    lcd.setCursor(112, 90);
    lcd.printf("%d", emby.active_sessions);

    lcd.setTextColor(C_DIM, C_BG);
    lcd.setCursor(SAFE_L, 110);
    lcd.print("Online:");
    lcd.setTextColor(C_TEXT, C_BG);
    lcd.setCursor(98, 110);
    lcd.printf("%d", emby.users_online);

    int infoY = 130;
    if (emby.transcoding > 0) {
        lcd.setTextColor(C_DIM, C_BG);
        lcd.setCursor(SAFE_L, 130);
        lcd.print("Transcod:");
        lcd.setTextColor(C_YELLOW, C_BG);
        lcd.setCursor(110, 130);
        lcd.printf("%d", emby.transcoding);
        infoY = 148;
    }

    lcd.drawFastHLine(SAFE_L, infoY, 208, C_LINE);

    int vy = infoY + 8;
    for (int i = 0; i < emby.viewers_count && i < 2; i++) {
        const auto& v = emby.viewers[i];
        lcd.setTextColor(C_ACCENT, C_BG);
        lcd.setTextSize(1);
        lcd.setCursor(SAFE_L, vy);
        lcd.print(v.user[0] ? v.user : "-");
        lcd.setTextColor(C_DIM, C_BG);
        lcd.setCursor(76, vy);
        lcd.print(v.title[0] ? v.title : "-");
        lcd.setTextColor(v.transcoding ? C_YELLOW : C_GREEN, C_BG);
        lcd.setCursor(206, vy);
        lcd.print(v.transcoding ? "T" : "D");
        vy += 14;
    }

    uint16_t cpuCol = metricColor(emby.cpu, 70, 85);
    lcd.setTextColor(C_DIM, C_BG);
    lcd.setCursor(SAFE_L, 206);
    lcd.print("CPU");
    lcd.setTextColor(cpuCol, C_BG);
    lcd.setCursor(156, 206);
    lcd.printf("%.0f%%", emby.cpu);
    drawBar(SAFE_L, 220, 208, 7, emby.cpu, cpuCol);

    uint16_t memCol = metricColor(emby.mem, 70, 85);
    lcd.setTextColor(C_DIM, C_BG);
    lcd.setCursor(SAFE_L, 232);
    lcd.print("RAM");
    lcd.setTextColor(memCol, C_BG);
    lcd.setCursor(156, 232);
    lcd.printf("%.0f%%", emby.mem);
    drawBar(SAFE_L, 246, 208, 7, emby.mem, memCol);

    drawPageDots();
}

void renderPage() {
    switch (currentPage) {
        case PAGE_SYSTEM_A: drawSystemPage(machineNameA, sysA); break;
        case PAGE_SYSTEM_B: drawSystemPage(machineNameB, sysB); break;
        case PAGE_CONTAINERS: drawContainersPage(); break;
        case PAGE_TORRENTS: drawTorrentsPage(); break;
        case PAGE_EMBY: drawEmbyPage(); break;
        default: drawSystemPage(machineNameA, sysA); break;
    }
}

void setup() {
    Serial.begin(115200);
    delay(300);
#if DASH_DEBUG_SERIAL
    Serial.println("\n=== HomeDash boot ===");
    Serial.printf("API=%s\n", API_BASE);
    Serial.printf("Selector A=%s | Selector B=%s\n", MACHINE_SELECTOR_A, MACHINE_SELECTOR_B);
#endif

    pinMode(41, OUTPUT);
    digitalWrite(41, HIGH);
    pinMode(33, OUTPUT);
    digitalWrite(33, LOW);
    pinMode(42, OUTPUT);
    digitalWrite(42, LOW);

    pinMode(PIN_LCD_BL, OUTPUT);
    digitalWrite(PIN_LCD_BL, HIGH);
    pinMode(PIN_BTN_SCREEN, INPUT_PULLUP);

#if BOARD_HAS_TOUCH
    touchInit();
#endif

    bool lcdOk = lcd.init();
    lcd.setRotation(0);
#if DASH_DEBUG_SERIAL
    Serial.printf("lcd.init=%s\n", lcdOk ? "OK" : "FAIL");
#endif

    if (!lcdOk) {
        lcd.fillScreen(C_BG);
        lcd.setTextColor(C_RED, C_BG);
        lcd.setTextSize(2);
        lcd.setCursor(20, 120);
        lcd.print("LCD init failed");
        while (true) delay(1000);
    }

    lcd.fillScreen(C_BG);
    lcd.setTextColor(C_TEXT, C_BG);
    lcd.setTextSize(2);
    lcd.setCursor(20, 110);
    lcd.print("Conectando WiFi...");

    WiFi.begin(WIFI_SSID, WIFI_PASS);
    uint8_t tries = 0;
    while (WiFi.status() != WL_CONNECTED && tries < 50) {
        delay(200);
        tries++;
    }
#if DASH_DEBUG_SERIAL
    Serial.printf("wifi=%s tries=%u ip=%s\n", WiFi.status() == WL_CONNECTED ? "OK" : "FAIL",
                  (unsigned)tries, WiFi.localIP().toString().c_str());
#endif

    uint32_t now = millis();
    lastSystemAMs = now;
    lastSystemBMs = now;
    lastContainersMs = now;
    lastTorrentsMs = now;
    lastEmbyMs = now;
    lastPageMs = now;
    lastConfigTryMs = now;

    if (WiFi.status() == WL_CONNECTED) {
        configTime(TZ_GMT_OFFSET_SEC, TZ_DAYLIGHT_SEC, "pool.ntp.org");
        loadConfigIds();
        fetchSystemFor(machineIdA, MACHINE_NET_IFACE_A, sysA, "Machine A ID missing");
        fetchSystemFor(machineIdB, MACHINE_NET_IFACE_B, sysB, "Machine B not configured");
        fetchContainers();
        fetchTorrents();
        fetchEmby();
    } else {
        sysA.ok = false;
        strlcpy(sysA.err, "WiFi connect timeout", sizeof(sysA.err));
    }

    renderPage();
}

void loop() {
    uint32_t now = millis();
    bool redraw = false;

    // Physical BOOT button toggles screen backlight ON/OFF.
    bool btnPressed = (digitalRead(PIN_BTN_SCREEN) == LOW);
    if (btnPressed && !lastScreenBtnPressed && (now - lastScreenBtnMs >= SCREEN_BTN_DEBOUNCE_MS)) {
        screenOn = !screenOn;
        digitalWrite(PIN_LCD_BL, screenOn ? HIGH : LOW);
        lastScreenBtnMs = now;
        if (screenOn) redraw = true;
    }
    lastScreenBtnPressed = btnPressed;

    if (WiFi.status() != WL_CONNECTED) {
        WiFi.reconnect();
        delay(200);
        return;
    }

    if ((machineIdA[0] == '\0' || torrentId[0] == '\0' || embyId[0] == '\0') && (now - lastConfigTryMs > 30000)) {
        loadConfigIds();
        lastConfigTryMs = now;
    }

    if (now - lastSystemAMs >= REFRESH_SYSTEM) {
        fetchSystemFor(machineIdA, MACHINE_NET_IFACE_A, sysA, "Machine A ID missing");
        lastSystemAMs = now;
        if (currentPage == PAGE_SYSTEM_A) redraw = true;
    }

    if (now - lastSystemBMs >= REFRESH_SYSTEM) {
        fetchSystemFor(machineIdB, MACHINE_NET_IFACE_B, sysB, "Machine B not configured");
        lastSystemBMs = now;
        if (currentPage == PAGE_SYSTEM_B) redraw = true;
    }

    if (now - lastContainersMs >= REFRESH_CONTAINERS) {
        fetchContainers();
        lastContainersMs = now;
        if (currentPage == PAGE_CONTAINERS) redraw = true;
    }

    if (now - lastTorrentsMs >= REFRESH_TORRENTS) {
        fetchTorrents();
        lastTorrentsMs = now;
        if (currentPage == PAGE_TORRENTS) redraw = true;
    }

    if (now - lastEmbyMs >= REFRESH_SYSTEM) {
        fetchEmby();
        lastEmbyMs = now;
        if (currentPage == PAGE_EMBY) redraw = true;
    }

#if BOARD_HAS_TOUCH
    if (screenOn) {
        int16_t tx = -1, ty = -1;
        bool tapped = touchReadPoint(tx, ty);
        uint8_t gest = touchRead();
        if (gest == GEST_UP || gest == GEST_DOWN) {
            if (now - lastGestureMs < TOUCH_SCROLL_COOLDOWN_MS) gest = GEST_NONE;
        }
        if (tapped && (now - lastTapMs >= TOUCH_TAP_COOLDOWN_MS)) {
            // Wide bottom navigation zones.
            if (ty >= 246 && ty <= 279) {
                if (tx >= 0 && tx <= 112) {
                    currentPage = (currentPage - 1 + PAGE_COUNT) % PAGE_COUNT;
                    containersScroll = 0;
                    torrentsScroll = 0;
                    lastPageMs = now;
                    lastTapMs = now;
                    redraw = true;
                } else if (tx >= 128 && tx <= 239) {
                    currentPage = (currentPage + 1) % PAGE_COUNT;
                    containersScroll = 0;
                    torrentsScroll = 0;
                    lastPageMs = now;
                    lastTapMs = now;
                    redraw = true;
                }
            }
        } else if (gest == GEST_LEFT) {
            // Lateral swipe disabled on purpose (too sensitive on this panel).
        } else if (gest == GEST_RIGHT) {
            // Lateral swipe disabled on purpose (too sensitive on this panel).
        } else if (gest == GEST_DOWN) {
            if (currentPage == PAGE_CONTAINERS) {
                containersScroll++;
                lastGestureMs = now;
                redraw = true;
            } else if (currentPage == PAGE_TORRENTS) {
                torrentsScroll++;
                lastGestureMs = now;
                redraw = true;
            }
        } else if (gest == GEST_UP) {
            if (currentPage == PAGE_CONTAINERS) {
                containersScroll--;
                lastGestureMs = now;
                redraw = true;
            } else if (currentPage == PAGE_TORRENTS) {
                torrentsScroll--;
                lastGestureMs = now;
                redraw = true;
            }
        }
    }
#else
    if (now - lastPageMs >= 9000) {
        currentPage = (currentPage + 1) % PAGE_COUNT;
        lastPageMs = now;
        redraw = true;
    }
#endif

    if (redraw && screenOn) renderPage();

    delay(20);
}

