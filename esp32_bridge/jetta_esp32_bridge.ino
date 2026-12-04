/*
 * 2013 VW Jetta SE (2.5L 07K, Automatic) — ESP32 Deep CAN + GPS + Connected Media Bridge (Pro V3.1)
 *
 * Pro V3.1 Additions (All New Connected Features Strictly OFF by Default):
 *   - #6 On-Demand OBD-II Mode 03 DTC Scanner & Mode 04 Clear (RPM=0 guarded) -> UDP :35558 ('VWDT')
 *   - #8 Auto "Last Parked" Pin Portal (/parked) with clickable Google/Apple Maps links (NVS persisted)
 *   - #10 Unified Wireless SD File & cameras.csv Manager (/files) proxying path-jailed 3DS TCP :8081
 *   - #11 Live Weather & Road-Freeze Fusion (Open-Meteo 15-min poll, OFF by default) -> UDP :35558 ('VWWX')
 */

#include <WiFi.h>
#include <WiFiUdp.h>
#include <WiFiClientSecure.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <HTTPClient.h>
#include "mbedtls/sha256.h"
#include "driver/twai.h"

const char* AP_SSID = "VW_JETTA_CAN";
const char* AP_PASS = "volkswagen";
const char* MDNS_HOSTNAME = "jetta3ds";

const uint16_t UDP_TELEMETRY_PORT  = 35555;
const uint16_t UDP_MEDIA_META_PORT = 35556;
const uint16_t UDP_MEDIA_CMD_PORT  = 35557;
const uint16_t UDP_AUX_PORT        = 35558; // DTC ('VWDT') & Live Weather ('VWWX')
const uint16_t TCP_3DS_UPLOAD_PORT = 8081;

#define CAN_TX_PIN GPIO_NUM_4
#define CAN_RX_PIN GPIO_NUM_5
#define GPS_RX_PIN 16
#define GPS_TX_PIN 17

static const char* SPOTIFY_AUTH_URL   = "https://accounts.spotify.com/authorize";
static const char* SPOTIFY_TOKEN_URL  = "https://accounts.spotify.com/api/token";
static const char* SPOTIFY_API_BASE   = "https://api.spotify.com/v1/me/player";

enum MediaCmdId : uint8_t {
    MEDIA_CMD_HELLO       = 0,
    MEDIA_CMD_PLAY_PAUSE  = 1,
    MEDIA_CMD_NEXT        = 2,
    MEDIA_CMD_PREV        = 3,
    MEDIA_CMD_VOL_UP      = 4,
    MEDIA_CMD_VOL_DOWN    = 5,
    MEDIA_CMD_DTC_SCAN    = 6,
    MEDIA_CMD_DTC_CLEAR   = 7,
    MEDIA_CMD_WEATHER_CFG   = 8,
    MEDIA_CMD_SEND_MAPS_PIN = 9
};

HardwareSerial gpsSerial(2);
WiFiUDP udpTelemetry;
WiFiUDP udpMedia;
WebServer webServer(80);
Preferences prefs;

#pragma pack(push, 1)
typedef struct {
    uint32_t magic;
    uint16_t packet_seq;
    uint16_t rpm;
    uint8_t  speed_kmh;
    int8_t   coolant_c;
    int8_t   intake_c;
    uint8_t  throttle_pct;
    uint8_t  engine_load_pct;
    uint16_t map_kpa;
    uint16_t maf_gps;
    int16_t  stft_pct;
    int16_t  ltft_pct;
    int8_t   timing_deg;
    uint8_t  fuel_level_pct;
    uint16_t ecu_mv;
    uint8_t  current_gear;
    uint8_t  target_gear;
    int8_t   atf_temp_c;
    int16_t  tcc_slip_rpm;
    uint8_t  tcc_state;
    uint16_t wheel_speed_fl;
    uint16_t wheel_speed_fr;
    uint16_t wheel_speed_rl;
    uint16_t wheel_speed_rr;
    int16_t  steering_angle_deg;
    uint16_t brake_pressure_bar;
    int16_t  lat_g_milli;
    int16_t  lon_g_milli;
    int16_t  yaw_rate_deg_s;
    uint8_t  cyl_knock[5];
    uint8_t  cyl_misfire[5];
    int16_t  engine_torque_nm;
    uint16_t lambda_afr_milli;
    int8_t   vvt_cam_angle;
    int8_t   oil_temp_c;
    uint8_t  doors_mask;
    uint8_t  lights_mask;
    uint8_t  fuel_liters;
    uint8_t  ac_pressure_bar;
    uint8_t  ac_torque_nm;
    int8_t   evap_temp_c;
    int32_t  gps_lat_e7;
    int32_t  gps_lon_e7;
    uint16_t gps_heading_deg;
    uint16_t gps_speed_cms;
    int16_t  gps_alt_m;
    uint8_t  gps_satellites;
    uint8_t  gps_fix;
    uint8_t  dtc_count;
    uint8_t  flags;
    uint16_t checksum;
} esp32_telemetry_packet_t;

typedef struct {
    uint32_t magic;             // 0x56574D44 ('VWMD')
    uint8_t  flags;
    uint8_t  volume_pct;
    uint16_t seq;
    uint32_t progress_ms;
    uint32_t duration_ms;
    char     title[64];
    char     artist[64];
    char     album[62];
    uint16_t checksum;
} esp32_media_packet_t;

typedef struct {
    uint32_t magic;             // 0x56574D43 ('VWMC')
    uint8_t  cmd;
    uint8_t  param;
    uint16_t checksum;
} esp32_media_cmd_t;

typedef struct {
    uint32_t magic;             // 0x56574454 ('VWDT')
    uint8_t  count;
    uint8_t  reserved;
    uint16_t codes[12];
    uint16_t checksum;
} esp32_dtc_packet_t;

typedef struct {
    uint32_t magic;             // 0x56575758 ('VWWX')
    int16_t  temp_c_x10;
    uint16_t precip_mm_x10;
    uint16_t wind_kmh_x10;
    uint8_t  wmo_code;
    uint8_t  valid;
    uint16_t checksum;
} esp32_weather_packet_t;

typedef struct {
    uint32_t magic;             // 0x5657504B ('VWPK')
    int32_t  lat_e7;
    int32_t  lon_e7;
    uint16_t checksum;
} esp32_parked_pin_t;

typedef struct {
    uint32_t magic;             // 0x56574750 ('VWGP')
    int32_t  lat_e7;
    int32_t  lon_e7;
    uint8_t  trip_cat;          // 0:None, 1:Commute, 2:Errands, 3:RoadTrip, 4:Sport
    uint8_t  push_phone;        // 1 = dispatch phone notification now
    uint16_t checksum;
} esp32_maps_pin_req_t;
#pragma pack(pop)

static esp32_telemetry_packet_t g_packet;
static uint16_t s_seq = 0;
static uint32_t s_last_broadcast = 0;

// Shared DTC collection state between Core 1 CAN RX and Core 0 OBD-II request
static volatile bool     s_dtc_scan_pending  = false;
static volatile bool     s_dtc_clear_pending = false;
static volatile bool     s_dtc_reply_ready   = false;
static esp32_dtc_packet_t s_dtc_pkt;

// Connected Bridge Preferences & State (STRICT DEFAULTS: OFF)
static String s_home_ssid = "", s_home_pass = "";
static String s_hot_ssid  = "", s_hot_pass  = "";
static String s_3ds_ip_str = "192.168.4.2";
static bool   s_mdns_started = false;
static bool   s_sta_try_hotspot = false;
static uint32_t s_last_sta_attempt_ms = 0;

static bool   s_spotify_relay_enabled = false; // STRICT DEFAULT OFF
static String s_spotify_client_id     = "";
static String s_spotify_refresh_token = "";
static String s_spotify_access_token  = "";
static String s_pkce_verifier         = "";
static uint32_t s_token_expiry_ms     = 0;
static uint32_t s_last_spotify_poll   = 0;
static uint16_t s_media_seq           = 0;
static esp32_media_packet_t g_media_pkt;

// #11 Live Weather State (STRICT DEFAULT OFF)
static bool     s_weather_relay_enabled = false;
static uint32_t s_last_weather_poll_ms  = 0;
static esp32_weather_packet_t g_wx_pkt;

// #8 Last Parked Pin & Phone Google Maps Push (persisted in NVS)
static double s_parked_lat = 0.0;
static double s_parked_lon = 0.0;
static bool   s_has_parked_pin = false;
static String s_phone_ntfy_topic  = "";
static String s_phone_webhook_url = "";
static String s_parked_trip_name  = "Drive";
static volatile bool s_maps_push_pending = false;
static String s_last_push_status  = "Idle";

// Streaming Upload Proxy State
static WiFiClient s_upload_client;
static bool       s_upload_active = false;
static bool       s_upload_ok     = false;
static String     s_upload_error  = "";
static uint32_t   s_upload_bytes  = 0;

static uint16_t computeChecksum(const uint8_t* ptr, size_t len) {
    uint16_t sum = 0;
    for (size_t i = 0; i < len; i++) sum += ptr[i];
    return sum;
}

static String base64UrlEncode(const uint8_t* data, size_t len) {
    static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    String out;
    out.reserve((len * 4) / 3 + 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = ((uint32_t)data[i]) << 16;
        if (i + 1 < len) v |= ((uint32_t)data[i + 1]) << 8;
        if (i + 2 < len) v |= (uint32_t)data[i + 2];
        out += tbl[(v >> 18) & 0x3F];
        out += tbl[(v >> 12) & 0x3F];
        if (i + 1 < len) out += tbl[(v >> 6) & 0x3F];
        if (i + 2 < len) out += tbl[v & 0x3F];
    }
    return out;
}

static String generatePkceVerifier() {
    uint8_t rnd[32];
    for (int i = 0; i < 32; i++) rnd[i] = (uint8_t)(esp_random() & 0xFF);
    return base64UrlEncode(rnd, sizeof(rnd));
}

static String computePkceChallenge(const String& verifier) {
    uint8_t hash[32];
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    mbedtls_sha256_starts(&ctx, 0);
    mbedtls_sha256_update(&ctx, (const unsigned char*)verifier.c_str(), verifier.length());
    mbedtls_sha256_finish(&ctx, hash);
    mbedtls_sha256_free(&ctx);
    return base64UrlEncode(hash, sizeof(hash));
}

static String sanitizeFilename(const String& raw) {
    String clean;
    for (size_t i = 0; i < raw.length() && clean.length() < 48; i++) {
        char c = raw[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == ' ') {
            if (c == '.' && clean.endsWith(".")) continue;
            clean += c;
        }
    }
    clean.trim();
    if (clean.length() == 0) clean = "track.wav";
    return clean;
}

static String extractJsonString(const String& json, const char* key, size_t startPos = 0) {
    String needle = String("\"") + key + "\":\"";
    int idx = json.indexOf(needle, startPos);
    if (idx < 0) return "";
    idx += needle.length();
    String val;
    while (idx < (int)json.length()) {
        char c = json[idx++];
        if (c == '\\' && idx < (int)json.length()) {
            char next = json[idx++];
            if (next == '"' || next == '\\' || next == '/') val += next;
            else if (next == 'n') val += ' ';
            continue;
        }
        if (c == '"') break;
        val += c;
    }
    return val;
}

static float extractJsonFloat(const String& json, const char* key, size_t startPos = 0, float fallback = 0.0f) {
    String needle = String("\"") + key + "\":";
    int idx = json.indexOf(needle, startPos);
    if (idx < 0) return fallback;
    idx += needle.length();
    while (idx < (int)json.length() && json[idx] == ' ') idx++;
    return json.substring(idx).toFloat();
}

static int32_t extractJsonInt(const String& json, const char* key, int32_t fallback = 0) {
    String needle = String("\"") + key + "\":";
    int idx = json.indexOf(needle);
    if (idx < 0) return fallback;
    idx += needle.length();
    while (idx < (int)json.length() && json[idx] == ' ') idx++;
    return json.substring(idx).toInt();
}

static bool extractJsonBool(const String& json, const char* key, bool fallback = false) {
    String needle = String("\"") + key + "\":";
    int idx = json.indexOf(needle);
    if (idx < 0) return fallback;
    idx += needle.length();
    while (idx < (int)json.length() && json[idx] == ' ') idx++;
    return json.startsWith("true", idx);
}

static void loadPreferences() {
    prefs.begin("jetta3ds", true);
    s_home_ssid             = prefs.getString("home_ssid", "");
    s_home_pass             = prefs.getString("home_pass", "");
    s_hot_ssid              = prefs.getString("hot_ssid", "");
    s_hot_pass              = prefs.getString("hot_pass", "");
    s_3ds_ip_str            = prefs.getString("ip_3ds", "192.168.4.2");
    s_spotify_relay_enabled = prefs.getBool("sp_en", false); // STRICT DEFAULT OFF
    s_spotify_client_id     = prefs.getString("sp_cid", "");
    s_spotify_refresh_token = prefs.getString("sp_ref", "");
    s_weather_relay_enabled = prefs.getBool("wx_en", false); // STRICT DEFAULT OFF
    s_has_parked_pin        = prefs.getBool("pk_ok", false);
    s_parked_lat            = prefs.getDouble("pk_lat", 0.0);
    s_parked_lon            = prefs.getDouble("pk_lon", 0.0);
    s_phone_ntfy_topic      = prefs.getString("pk_ntfy", "");
    s_phone_webhook_url     = prefs.getString("pk_hook", "");
    s_parked_trip_name      = prefs.getString("pk_trip", "Drive");
    prefs.end();
}

static void saveWifiPreferences() {
    prefs.begin("jetta3ds", false);
    prefs.putString("home_ssid", s_home_ssid);
    prefs.putString("home_pass", s_home_pass);
    prefs.putString("hot_ssid", s_hot_ssid);
    prefs.putString("hot_pass", s_hot_pass);
    prefs.putString("ip_3ds", s_3ds_ip_str);
    prefs.end();
}

static void saveSpotifyPreferences() {
    prefs.begin("jetta3ds", false);
    prefs.putBool("sp_en", s_spotify_relay_enabled);
    prefs.putString("sp_cid", s_spotify_client_id);
    prefs.putString("sp_ref", s_spotify_refresh_token);
    prefs.end();
}

static void saveWeatherPreference() {
    prefs.begin("jetta3ds", false);
    prefs.putBool("wx_en", s_weather_relay_enabled);
    prefs.end();
}

static void saveParkedPinPreferences() {
    prefs.begin("jetta3ds", false);
    prefs.putBool("pk_ok", s_has_parked_pin);
    prefs.putDouble("pk_lat", s_parked_lat);
    prefs.putDouble("pk_lon", s_parked_lon);
    prefs.putString("pk_ntfy", s_phone_ntfy_topic);
    prefs.putString("pk_hook", s_phone_webhook_url);
    prefs.putString("pk_trip", s_parked_trip_name);
    prefs.end();
}

static const char* tripCategoryName(uint8_t cat) {
    switch (cat) {
        case 1: return "Commute";
        case 2: return "Errands";
        case 3: return "Road Trip";
        case 4: return "Sport / Fun";
        default: return "Drive";
    }
}

static void pushMapsPinToPhone() {
    if (!s_has_parked_pin) {
        s_last_push_status = "No GPS pin saved yet";
        return;
    }
    String coords = String(s_parked_lat, 6) + "," + String(s_parked_lon, 6);
    String mapsUrl = "https://maps.google.com/?q=" + coords;
    if (WiFi.status() != WL_CONNECTED) {
        s_last_push_status = "Saved to /parked (Offline - scan QR)";
        return;
    }

    int code = 0;
    if (s_phone_ntfy_topic.length() > 0) {
        HTTPClient http;
        http.begin("https://ntfy.sh/" + s_phone_ntfy_topic);
        http.addHeader("Title", "VW Jetta Trip Ended (" + s_parked_trip_name + ")");
        http.addHeader("Click", mapsUrl);
        http.addHeader("Actions", "view, Open Google Maps, " + mapsUrl);
        String body = "Trip: " + s_parked_trip_name + "\nCoords: " + coords + "\n" + mapsUrl;
        code = http.POST(body);
        http.end();
    }
    if (s_phone_webhook_url.length() > 0) {
        HTTPClient http;
        http.begin(s_phone_webhook_url);
        http.addHeader("Content-Type", "application/json");
        String json = "{\"trip\":\"" + s_parked_trip_name + "\",\"lat\":" + String(s_parked_lat, 6) +
                      ",\"lon\":" + String(s_parked_lon, 6) + ",\"google_maps\":\"" + mapsUrl + "\"}";
        int wcode = http.POST(json);
        if (code == 0) code = wcode;
        http.end();
    }

    if (s_phone_ntfy_topic.length() == 0 && s_phone_webhook_url.length() == 0) {
        s_last_push_status = "Set ntfy topic in /parked";
    } else if (code >= 200 && code < 300) {
        s_last_push_status = "Sent to phone (HTTP " + String(code) + ")";
    } else {
        s_last_push_status = "Push failed (HTTP " + String(code) + ")";
    }
}

// =========================================================================
// CAN & GPS SUBSYSTEM (Core 1 — 50 Hz Telemetry + On-Demand OBD-II Mode 03/04)
// =========================================================================

void setupCAN() {
    twai_general_config_t g_config = TWAI_GENERAL_CONFIG_DEFAULT(CAN_TX_PIN, CAN_RX_PIN, TWAI_MODE_NORMAL);
    twai_timing_config_t t_config = TWAI_TIMING_CONFIG_500KBITS();
    twai_filter_config_t f_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();

    if (twai_driver_install(&g_config, &t_config, &f_config) == ESP_OK) {
        twai_start();
        Serial.println("[CAN] TWAI driver active at 500 kbps.");
    }
}

static void sendObdRequest(uint8_t mode) {
    twai_message_t tx;
    memset(&tx, 0, sizeof(tx));
    tx.identifier = 0x7DF;
    tx.data_length_code = 8;
    tx.data[0] = 0x01;
    tx.data[1] = mode; // 0x03 = Read DTCs, 0x04 = Clear DTCs
    twai_transmit(&tx, pdMS_TO_TICKS(10));
}

void parseNMEALine(char* line) {
    if (strncmp(line, "$GPRMC", 6) == 0) {
        char* token; int field = 0; char* p = line; bool valid = false;
        while ((token = strsep(&p, ",")) != NULL) {
            if (field == 2) { valid = (token[0] == 'A'); g_packet.gps_fix = valid ? 1 : 0; }
            else if (field == 3 && valid && strlen(token) >= 4) {
                float raw = atof(token); int deg = (int)(raw / 100);
                g_packet.gps_lat_e7 = (int32_t)((deg + (raw - deg * 100) / 60.0f) * 10000000.0f);
            } else if (field == 4 && valid && token[0] == 'S') g_packet.gps_lat_e7 = -g_packet.gps_lat_e7;
            else if (field == 5 && valid && strlen(token) >= 5) {
                float raw = atof(token); int deg = (int)(raw / 100);
                g_packet.gps_lon_e7 = (int32_t)((deg + (raw - deg * 100) / 60.0f) * 10000000.0f);
            } else if (field == 6 && valid && token[0] == 'W') g_packet.gps_lon_e7 = -g_packet.gps_lon_e7;
            else if (field == 7 && valid) g_packet.gps_speed_cms = (uint16_t)(atof(token) * 51.4444f);
            else if (field == 8 && valid) g_packet.gps_heading_deg = (uint16_t)(atof(token) * 10.0f);
            field++;
        }
    } else if (strncmp(line, "$GPGGA", 6) == 0) {
        char* token; int field = 0; char* p = line;
        while ((token = strsep(&p, ",")) != NULL) {
            if (field == 7) g_packet.gps_satellites = (uint8_t)atoi(token);
            else if (field == 9) g_packet.gps_alt_m = (int16_t)atof(token);
            field++;
        }
    }
}

void processCANMessage(const twai_message_t& msg) {
    // OBD-II Mode 03 DTC Reply from ECM (0x7E8) or 09G TCM (0x7E9)
    if ((msg.identifier == 0x7E8 || msg.identifier == 0x7E9) && msg.data_length_code >= 4) {
        if (msg.data[1] == 0x43) { // Single-frame Mode 03 positive response
            uint8_t n_codes = msg.data[2];
            for (int i = 0; i < n_codes && (3 + i * 2 + 1) < msg.data_length_code; i++) {
                uint16_t code = ((uint16_t)msg.data[3 + i * 2] << 8) | msg.data[4 + i * 2];
                if (code != 0 && s_dtc_pkt.count < 12) {
                    s_dtc_pkt.codes[s_dtc_pkt.count++] = code;
                }
            }
            g_packet.dtc_count = s_dtc_pkt.count;
            s_dtc_reply_ready = true;
            return;
        }
    }

    if (msg.identifier == 0x280 && msg.data_length_code >= 8) {
        g_packet.rpm = (msg.data[3] << 8) | msg.data[2];
        g_packet.throttle_pct = (msg.data[5] * 100) / 255;
        g_packet.engine_torque_nm = (int16_t)((msg.data[1] * 1.5f) - 50.0f);
        return;
    }
    if (msg.identifier == 0x288 && msg.data_length_code >= 8) {
        g_packet.coolant_c = (int8_t)((msg.data[1] * 0.75f) - 48.0f);
        return;
    }
    if (msg.identifier == 0x0C2 && msg.data_length_code >= 4) {
        int16_t raw_angle = (msg.data[1] << 8) | msg.data[0];
        g_packet.steering_angle_deg = (int16_t)(raw_angle / 10);
        return;
    }
    if (msg.identifier == 0x1A0 && msg.data_length_code >= 8) {
        g_packet.wheel_speed_fl = ((msg.data[1] << 8) | msg.data[0]);
        g_packet.wheel_speed_fr = ((msg.data[3] << 8) | msg.data[2]);
        g_packet.brake_pressure_bar = (msg.data[4] * 10);
        g_packet.speed_kmh = (uint8_t)(g_packet.wheel_speed_fl / 100);
        return;
    }
    if (msg.identifier == 0x540 && msg.data_length_code >= 8) {
        uint8_t g = msg.data[0] & 0x0F;
        if (g >= 1 && g <= 6) g_packet.current_gear = 4 + g;
        else if (g == 11) g_packet.current_gear = 0;
        else if (g == 12) g_packet.current_gear = 1;
        else if (g == 13) g_packet.current_gear = 2;
        else g_packet.current_gear = 3;
        g_packet.atf_temp_c = (int8_t)(msg.data[2] - 40);
        g_packet.tcc_state = (msg.data[3] >> 2) & 0x03;
        return;
    }
    if (msg.identifier == 0x380 && msg.data_length_code >= 4) {
        g_packet.doors_mask = msg.data[0] & 0x3F;
        g_packet.lights_mask = msg.data[1] & 0x3F;
        return;
    }
}

// =========================================================================
// OPTION 2: OFFICIAL SPOTIFY WEB API RELAY & #11 OPEN-METEO WEATHER (Core 0)
// =========================================================================

static bool refreshSpotifyAccessToken() {
    if (s_spotify_client_id.length() == 0 || s_spotify_refresh_token.length() == 0) return false;
    if (WiFi.status() != WL_CONNECTED) return false;

    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;
    if (!http.begin(client, SPOTIFY_TOKEN_URL)) return false;
    http.addHeader("Content-Type", "application/x-www-form-urlencoded");
    String body = "grant_type=refresh_token&refresh_token=" + s_spotify_refresh_token +
                  "&client_id=" + s_spotify_client_id;
    int code = http.POST(body);
    if (code == 200) {
        String payload = http.getString();
        String newAccess = extractJsonString(payload, "access_token");
        String newRefresh = extractJsonString(payload, "refresh_token");
        int32_t expiresIn = extractJsonInt(payload, "expires_in", 3600);
        if (newAccess.length() > 0) {
            s_spotify_access_token = newAccess;
            s_token_expiry_ms = millis() + (uint32_t)((expiresIn > 120 ? expiresIn - 120 : 60) * 1000UL);
        }
        if (newRefresh.length() > 0) {
            s_spotify_refresh_token = newRefresh;
            saveSpotifyPreferences();
        }
        http.end();
        return (s_spotify_access_token.length() > 0);
    }
    http.end();
    return false;
}

static bool ensureSpotifyToken() {
    if (s_spotify_access_token.length() > 0 && millis() < s_token_expiry_ms) return true;
    return refreshSpotifyAccessToken();
}

static void dispatchSpotifyCommand(uint8_t cmd, uint8_t param) {
    if (!s_spotify_relay_enabled || WiFi.status() != WL_CONNECTED) return;
    if (!ensureSpotifyToken()) return;

    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;

    String url = String(SPOTIFY_API_BASE);
    bool isPut = false;
    if (cmd == MEDIA_CMD_PLAY_PAUSE) {
        url += ((g_media_pkt.flags & 0x04) != 0) ? "/pause" : "/play";
        isPut = true;
    } else if (cmd == MEDIA_CMD_NEXT) {
        url += "/next";
    } else if (cmd == MEDIA_CMD_PREV) {
        url += "/previous";
    } else if (cmd == MEDIA_CMD_VOL_UP || cmd == MEDIA_CMD_VOL_DOWN) {
        int vol = (int)g_media_pkt.volume_pct + ((cmd == MEDIA_CMD_VOL_UP) ? (int)param : -(int)param);
        if (vol < 0) vol = 0; if (vol > 100) vol = 100;
        g_media_pkt.volume_pct = (uint8_t)vol;
        url += "/volume?volume_percent=" + String(vol);
        isPut = true;
    } else return;

    if (http.begin(client, url)) {
        http.addHeader("Authorization", "Bearer " + s_spotify_access_token);
        http.addHeader("Content-Length", "0");
        if (isPut) http.PUT("");
        else http.POST("");
        http.end();
    }
    s_last_spotify_poll = 0;
}

static void pollSpotifyNowPlaying() {
    bool staOk = (WiFi.status() == WL_CONNECTED);
    g_media_pkt.magic = 0x56574D44;
    g_media_pkt.flags = staOk ? 0x01 : 0x00;

    if (staOk && s_spotify_relay_enabled && ensureSpotifyToken()) {
        WiFiClientSecure client;
        client.setInsecure();
        HTTPClient http;
        if (http.begin(client, String(SPOTIFY_API_BASE) + "/currently-playing")) {
            http.addHeader("Authorization", "Bearer " + s_spotify_access_token);
            if (http.GET() == 200) {
                String json = http.getString();
                bool isPlaying = extractJsonBool(json, "is_playing", false);
                int32_t prog = extractJsonInt(json, "progress_ms", 0);
                int32_t dur  = extractJsonInt(json, "duration_ms", 0);
                int itemPos  = json.indexOf("\"item\"");
                int artPos   = json.indexOf("\"artists\"", itemPos > 0 ? itemPos : 0);
                int albPos   = json.indexOf("\"album\"", itemPos > 0 ? itemPos : 0);
                String artist = (artPos >= 0) ? extractJsonString(json, "name", artPos) : "";
                String album  = (albPos >= 0) ? extractJsonString(json, "name", albPos) : "";
                int trackKeyPos = json.indexOf("\"track_number\"", itemPos > 0 ? itemPos : 0);
                String title = "";
                if (trackKeyPos > itemPos) {
                    int nameIdx = json.lastIndexOf("\"name\":\"", trackKeyPos);
                    if (nameIdx >= 0) title = extractJsonString(json, "name", nameIdx);
                }
                if (title.length() == 0 && itemPos >= 0) title = extractJsonString(json, "name", itemPos);

                g_media_pkt.flags |= 0x02;
                if (isPlaying) g_media_pkt.flags |= 0x04;
                g_media_pkt.progress_ms = (uint32_t)(prog > 0 ? prog : 0);
                g_media_pkt.duration_ms = (uint32_t)(dur > 0 ? dur : 0);
                strncpy(g_media_pkt.title,  title.c_str(),  sizeof(g_media_pkt.title) - 1);
                strncpy(g_media_pkt.artist, artist.c_str(), sizeof(g_media_pkt.artist) - 1);
                strncpy(g_media_pkt.album,  album.c_str(),  sizeof(g_media_pkt.album) - 1);
            }
            http.end();
        }
    }

    g_media_pkt.seq = ++s_media_seq;
    g_media_pkt.checksum = computeChecksum((const uint8_t*)&g_media_pkt, sizeof(g_media_pkt) - 2);
    udpMedia.beginPacket(IPAddress(255, 255, 255, 255), UDP_MEDIA_META_PORT);
    udpMedia.write((const uint8_t*)&g_media_pkt, sizeof(g_media_pkt));
    udpMedia.endPacket();
}

// #11 Live Weather & Road-Freeze Fusion via free keyless Open-Meteo API (15-min interval, OFF by default)
static void pollLiveWeather() {
    if (!s_weather_relay_enabled || WiFi.status() != WL_CONNECTED) return;

    float lat = (float)g_packet.gps_lat_e7 / 10000000.0f;
    float lon = (float)g_packet.gps_lon_e7 / 10000000.0f;
    String url = "https://api.open-meteo.com/v1/forecast?latitude=" + String(lat, 4) +
                 "&longitude=" + String(lon, 4) +
                 "&current=temperature_2m,precipitation,weather_code,wind_speed_10m";

    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;
    if (http.begin(client, url)) {
        if (http.GET() == 200) {
            String json = http.getString();
            int curPos = json.indexOf("\"current\":");
            if (curPos >= 0) {
                float tC   = extractJsonFloat(json, "temperature_2m", curPos, 18.0f);
                float prMm = extractJsonFloat(json, "precipitation", curPos, 0.0f);
                float wKmh = extractJsonFloat(json, "wind_speed_10m", curPos, 0.0f);
                int wmo    = (int)extractJsonFloat(json, "weather_code", curPos, 0.0f);

                g_wx_pkt.magic         = 0x56575758; // 'VWWX'
                g_wx_pkt.temp_c_x10    = (int16_t)(tC * 10.0f);
                g_wx_pkt.precip_mm_x10 = (uint16_t)(prMm >= 0.0f ? prMm * 10.0f : 0);
                g_wx_pkt.wind_kmh_x10  = (uint16_t)(wKmh >= 0.0f ? wKmh * 10.0f : 0);
                g_wx_pkt.wmo_code      = (uint8_t)wmo;
                g_wx_pkt.valid         = 1;
                g_wx_pkt.checksum      = computeChecksum((const uint8_t*)&g_wx_pkt, sizeof(g_wx_pkt) - 2);

                udpMedia.beginPacket(IPAddress(255, 255, 255, 255), UDP_AUX_PORT);
                udpMedia.write((const uint8_t*)&g_wx_pkt, sizeof(g_wx_pkt));
                udpMedia.endPacket();
            }
        }
        http.end();
    }
}

// =========================================================================
// WEB PORTAL ROUTES (/, /wifi, /music, /files, /parked, /spotify)
// =========================================================================

static void handleRootPage() {
    String staState = (WiFi.status() == WL_CONNECTED)
        ? ("CONNECTED to " + WiFi.SSID() + " (" + WiFi.localIP().toString() + ")")
        : "OFFLINE (AP Only)";
    String html = "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
                  "<title>VW Jetta 3DS Pro V3.1 Bridge</title>"
                  "<style>body{font-family:sans-serif;background:#0d1320;color:#eef;padding:18px;max-width:640px;margin:auto}"
                  "a.btn{display:block;padding:14px;margin:10px 0;background:#1a65c0;color:#fff;text-decoration:none;border-radius:8px;font-weight:bold}"
                  ".card{background:#162033;padding:14px;border-radius:8px;margin-bottom:14px}</style></head><body>"
                  "<h2>VW Jetta 3DS Pro V3.1 Dual-Mode Bridge</h2>"
                  "<div class='card'><b>SoftAP (3DS):</b> VW_JETTA_CAN (192.168.4.1)<br>"
                  "<b>Detected 3DS IP:</b> " + s_3ds_ip_str + "<br>"
                  "<b>Upstream STA:</b> " + staState + "<br>"
                  "<b>Spotify Relay:</b> " + String(s_spotify_relay_enabled ? "ENABLED" : "OFF (Default)") + "<br>"
                  "<b>Live Weather Fusion:</b> " + String(s_weather_relay_enabled ? "ENABLED" : "OFF (Default)") + "</div>"
                  "<a class='btn' href='/music'>1. Wireless DRM-Free Music Uploader (to 3DS SD)</a>"
                  "<a class='btn' href='/files'>2. Unified Wireless SD File &amp; cameras.csv Manager</a>"
                  "<a class='btn' href='/parked'>3. Last Parked GPS Pin (Google / Apple Maps)</a>"
                  "<a class='btn' href='/spotify'>4. Official Spotify Remote Setup (OAuth PKCE)</a>"
                  "<a class='btn' href='/wifi'>5. Home Wi-Fi &amp; Phone Hotspot Auto-Join</a>"
                  "</body></html>";
    webServer.send(200, "text/html", html);
}

static void handleParkedPage() {
    String html = "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
                  "<title>Last Parked Location</title>"
                  "<style>body{font-family:sans-serif;background:#0d1320;color:#eef;padding:18px;max-width:600px;margin:auto}"
                  "a.btn,button{display:block;width:100%;padding:12px;margin:8px 0;background:#0a9955;color:#fff;text-decoration:none;border:none;border-radius:8px;font-weight:bold;text-align:center;cursor:pointer}"
                  "input{width:100%;padding:9px;margin:5px 0 10px;border-radius:6px;border:1px solid #345;background:#161f33;color:#fff;box-sizing:border-box}"
                  ".card{background:#161f33;padding:14px;border-radius:10px;margin:12px 0;border:1px solid #2b3a58}</style></head><body>"
                  "<h2>VW Jetta — Last Parked GPS Pin</h2>";
    if (s_has_parked_pin) {
        String coords = String(s_parked_lat, 6) + "," + String(s_parked_lon, 6);
        html += "<div class='card'><p>Last Trip: <b>" + s_parked_trip_name + "</b><br>"
                "Saved coordinates: <b>" + coords + "</b><br>"
                "Phone Push Status: <b>" + s_last_push_status + "</b></p>"
                "<a class='btn' href='https://maps.google.com/?q=" + coords + "'>Open in Google Maps</a>"
                "<a class='btn' style='background:#1570c5' href='https://maps.apple.com/?ll=" + coords + "&q=VW+Jetta'>Open in Apple Maps</a>"
                "<form method='POST' action='/parked/test'><button type='submit' style='background:#c47b14'>Push Pin to Phone Now</button></form></div>";
    } else {
        html += "<div class='card'><p>No parked pin recorded yet. Turn off ignition with GPS fix or tap Send Maps Pin on the console.</p></div>";
    }
    html += "<div class='card'><h3>Phone Push Config (ntfy.sh / Webhook)</h3>"
            "<p style='font-size:13px;color:#9bb'>Install free <b>ntfy</b> app on iOS/Android & subscribe to a unique topic name. "
            "Requires phone hotspot Wi-Fi connected on ESP32 STA.</p>"
            "<form method='POST' action='/parked/pushcfg'>"
            "ntfy.sh Topic:<input name='ntfy' value='" + s_phone_ntfy_topic + "' placeholder='e.g. my_vw_jetta_pin_77'>"
            "Optional Webhook URL:<input name='hook' value='" + s_phone_webhook_url + "' placeholder='https://...'>"
            "<button type='submit' style='background:#2563eb'>Save Push Settings</button></form></div>"
            "<p><a href='/' style='color:#6cf'>Back to Portal</a></p></body></html>";
    webServer.send(200, "text/html", html);
}

static void handleParkedPushCfgPage() {
    if (webServer.hasArg("ntfy")) s_phone_ntfy_topic = webServer.arg("ntfy");
    if (webServer.hasArg("hook")) s_phone_webhook_url = webServer.arg("hook");
    s_phone_ntfy_topic.trim();
    s_phone_webhook_url.trim();
    saveParkedPinPreferences();
    webServer.sendHeader("Location", "/parked");
    webServer.send(303, "text/plain", "");
}

static void handleParkedTestPage() {
    pushMapsPinToPhone();
    webServer.sendHeader("Location", "/parked");
    webServer.send(303, "text/plain", "");
}

// Helper to proxy a simple HTTP request to 3DS TCP :8081
static String proxy3dsSimpleHttp(const String& method, const String& pathAndQuery, int& outCode) {
    outCode = 502;
    IPAddress targetIp;
    if (!targetIp.fromString(s_3ds_ip_str)) targetIp = IPAddress(192, 168, 4, 2);
    WiFiClient cli;
    if (!cli.connect(targetIp, TCP_3DS_UPLOAD_PORT, 2500)) {
        return "3DS :8081 unreachable (Toggle SD Drop: ON in 3DS Jukebox tab)";
    }
    cli.print(method + " " + pathAndQuery + " HTTP/1.1\r\nHost: " + s_3ds_ip_str + "\r\nConnection: close\r\n\r\n");
    unsigned long start = millis();
    String resp;
    while ((cli.connected() || cli.available()) && (millis() - start) < 3000) {
        while (cli.available()) resp += (char)cli.read();
        delay(2);
    }
    cli.stop();
    int hdrEnd = resp.indexOf("\r\n\r\n");
    if (hdrEnd < 0) return "Invalid 3DS response";
    outCode = resp.startsWith("HTTP/1.1 200") ? 200 : 400;
    return resp.substring(hdrEnd + 4);
}

static void handleFilesPage() {
    String html = "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
                  "<title>3DS Unified Wireless SD Manager</title>"
                  "<style>body{font-family:sans-serif;background:#0d1320;color:#eef;padding:18px;max-width:660px;margin:auto}"
                  ".box{background:#162033;padding:14px;border-radius:8px;margin:12px 0}"
                  "button{padding:8px 12px;margin:3px;border:0;border-radius:5px;background:#1a75d0;color:#fff;cursor:pointer}"
                  "button.del{background:#c03030}</style></head><body>"
                  "<h2>Unified Wireless SD Manager (Pro V3.1)</h2>"
                  "<p>Requires <b>SD Drop: ON (:8081)</b> on the 3DS. Path-jailed to <code>sdmc:/music</code> &amp; <code>pro_v3_1</code> config/cameras.</p>"
                  "<div class='box'><h3>Upload cameras.csv / layout.cfg / profiles.cfg</h3>"
                  "<input type='file' id='cfgFile'><button onclick='uploadCfg()'>Upload to V3.1 Config</button></div>"
                  "<div class='box'><h3>SD Music Folder</h3><button onclick=\"loadDir('music')\">Refresh Music</button><div id='musicList'></div></div>"
                  "<div class='box'><h3>V3.1 Config &amp; Cameras</h3><button onclick=\"loadDir('cfg')\">Refresh Config</button><div id='cfgList'></div></div>"
                  "<p><a href='/' style='color:#6cf'>Back to Portal</a></p>"
                  "<script>"
                  "async function loadDir(d){const r=await fetch('/api/files/list?dir='+d);const t=await r.text();"
                  "const el=document.getElementById(d==='music'?'musicList':'cfgList');if(!r.ok){el.textContent=t;return;}"
                  "el.innerHTML='';t.trim().split('\\n').filter(Boolean).forEach(f=>{"
                  "el.innerHTML+='<div>'+f+' <a style=\"color:#6cf\" href=\"/api/files/download?dir='+d+'&name='+encodeURIComponent(f)+'\">[DL]</a> '"
                  "+'<button class=\"del\" onclick=\"delFile(\\''+d+'\\',\\''+encodeURIComponent(f)+'\\')\">Delete</button></div>';});}"
                  "async function delFile(d,n){await fetch('/api/files/delete?dir='+d+'&name='+n,{method:'POST'});loadDir(d);}"
                  "async function uploadCfg(){const f=document.getElementById('cfgFile').files[0];if(!f)return;"
                  "const fd=new FormData();fd.append('file',f,f.name);"
                  "const r=await fetch('/api/upload?dir=cfg&name='+encodeURIComponent(f.name),{method:'POST',body:fd});alert(await r.text());loadDir('cfg');}"
                  "</script></body></html>";
    webServer.send(200, "text/html", html);
}

static void handleApiFilesList() {
    String d = webServer.arg("dir") == "cfg" ? "cfg" : "music";
    int code = 502;
    String body = proxy3dsSimpleHttp("GET", "/list?dir=" + d, code);
    webServer.send(code, "text/plain", body);
}

static void handleApiFilesDelete() {
    String d = webServer.arg("dir") == "cfg" ? "cfg" : "music";
    String n = sanitizeFilename(webServer.arg("name"));
    int code = 502;
    String body = proxy3dsSimpleHttp("DELETE", "/delete?dir=" + d + "&name=" + n, code);
    webServer.send(code, "text/plain", body);
}

static void handleApiFilesDownload() {
    String d = webServer.arg("dir") == "cfg" ? "cfg" : "music";
    String n = sanitizeFilename(webServer.arg("name"));
    int code = 502;
    String body = proxy3dsSimpleHttp("GET", "/download?dir=" + d + "&name=" + n, code);
    webServer.send(code, "text/plain", body);
}

static void handleWifiPage() {
    if (webServer.method() == HTTP_POST) {
        s_home_ssid  = webServer.arg("home_ssid");
        s_home_pass  = webServer.arg("home_pass");
        s_hot_ssid   = webServer.arg("hot_ssid");
        s_hot_pass   = webServer.arg("hot_pass");
        String ip3ds = webServer.arg("ip_3ds");
        if (ip3ds.length() >= 7) s_3ds_ip_str = ip3ds;
        saveWifiPreferences();
        s_last_sta_attempt_ms = 0;
    }

    String html = "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
                  "<title>Wi-Fi Auto-Join Setup</title>"
                  "<style>body{font-family:sans-serif;background:#0d1320;color:#eef;padding:18px;max-width:600px;margin:auto}"
                  "input{width:100%;padding:10px;margin:6px 0 14px;box-sizing:border-box;border-radius:6px;border:1px solid #355}"
                  "button{padding:12px 20px;background:#0a9955;color:#fff;border:0;border-radius:6px;font-weight:bold}</style></head><body>"
                  "<h2>Zero-Switch Wi-Fi Auto-Join</h2>"
                  "<form method='POST' action='/wifi'>"
                  "<label>Slot A — Home Wi-Fi SSID:</label><input name='home_ssid' value='" + s_home_ssid + "'>"
                  "<label>Slot A — Home Wi-Fi Password:</label><input type='password' name='home_pass' value='" + s_home_pass + "'>"
                  "<label>Slot B — Phone Hotspot SSID:</label><input name='hot_ssid' value='" + s_hot_ssid + "'>"
                  "<label>Slot B — Phone Hotspot Password:</label><input type='password' name='hot_pass' value='" + s_hot_pass + "'>"
                  "<label>3DS SoftAP IP (auto-detected):</label><input name='ip_3ds' value='" + s_3ds_ip_str + "'>"
                  "<button type='submit'>Save &amp; Connect</button></form>"
                  "<p><a href='/' style='color:#6cf'>Back to Portal</a></p></body></html>";
    webServer.send(200, "text/html", html);
}

static const char MUSIC_UPLOAD_HTML[] PROGMEM = R"HTML(
<!DOCTYPE html><html><head><meta name="viewport" content="width=device-width,initial-scale=1">
<title>3DS Wireless DRM-Free Music Uploader</title>
<style>
body{font-family:sans-serif;background:#0d1320;color:#eef;padding:18px;max-width:640px;margin:auto}
.drop{border:2px dashed #4af;border-radius:10px;padding:28px;text-align:center;margin:14px 0;background:#142034}
button{padding:12px 20px;background:#1a75d0;color:#fff;border:0;border-radius:6px;font-weight:bold;cursor:pointer}
#log{background:#090d16;padding:12px;border-radius:6px;font-family:monospace;font-size:13px;white-space:pre-wrap;min-height:80px}
</style></head><body>
<h2>Wireless DRM-Free Music Uploader</h2>
<p>Drop your own DRM-free audio files (.mp3, .wav, .ogg, .flac). Make sure <b>SD Drop: ON (:8081)</b> is enabled in the 3DS Jukebox tab first.</p>
<div class="drop">
  <input type="file" id="files" accept="audio/*" multiple><br><br>
  <label><input type="checkbox" id="autoWav" checked> Auto-convert to 44.1kHz 16-bit Stereo WAV (&lt;1% 3DS CPU)</label><br><br>
  <button onclick="uploadAll()">Convert &amp; Send to 3DS SD</button>
</div>
<div id="log">Ready.</div>
<p><a href="/" style="color:#6cf">Back to Portal</a></p>
<script>
const logEl = document.getElementById('log');
function log(m){ logEl.textContent += '\n' + m; }
function encodeWav16Stereo44k(audioBuf){
  const sr = 44100, numCh = 2, srcLen = audioBuf.length;
  const ch0 = audioBuf.getChannelData(0);
  const ch1 = audioBuf.numberOfChannels > 1 ? audioBuf.getChannelData(1) : ch0;
  const ratio = audioBuf.sampleRate / sr, outLen = Math.floor(srcLen / ratio);
  const buf = new ArrayBuffer(44 + outLen * 4), v = new DataView(buf);
  const ws = (o, s) => { for(let i=0;i<s.length;i++) v.setUint8(o+i, s.charCodeAt(i)); };
  ws(0,'RIFF'); v.setUint32(4, 36 + outLen * 4, true); ws(8,'WAVE');
  ws(12,'fmt '); v.setUint32(16, 16, true); v.setUint16(20, 1, true);
  v.setUint16(22, numCh, true); v.setUint32(24, sr, true); v.setUint32(28, sr * 4, true);
  v.setUint16(32, 4, true); v.setUint16(34, 16, true);
  ws(36,'data'); v.setUint32(40, outLen * 4, true);
  let off = 44;
  for(let i=0;i<outLen;i++){
    const idx = Math.min(srcLen - 1, Math.floor(i * ratio));
    let l = Math.max(-1, Math.min(1, ch0[idx])), r = Math.max(-1, Math.min(1, ch1[idx]));
    v.setInt16(off, l < 0 ? l * 0x8000 : l * 0x7FFF, true); off += 2;
    v.setInt16(off, r < 0 ? r * 0x8000 : r * 0x7FFF, true); off += 2;
  }
  return new Blob([buf], {type:'audio/wav'});
}
async function uploadAll(){
  const input = document.getElementById('files');
  const convert = document.getElementById('autoWav').checked;
  if(!input.files.length){ log('No files selected.'); return; }
  const ctx = new (window.AudioContext || window.webkitAudioContext)();
  for(const f of input.files){
    try {
      let blob = f, outName = f.name;
      if(convert){
        log('Decoding ' + f.name + ' via Web Audio API...');
        const decoded = await ctx.decodeAudioData(await f.arrayBuffer());
        blob = encodeWav16Stereo44k(decoded);
        outName = f.name.replace(/\.[^.]+$/, '') + '.wav';
      }
      log('Streaming ' + outName + ' (' + Math.round(blob.size/1024) + ' KB) to 3DS...');
      const fd = new FormData(); fd.append('file', blob, outName);
      const res = await fetch('/api/upload?dir=music&name=' + encodeURIComponent(outName), {method:'POST', body:fd});
      log(res.ok ? ('DONE: ' + outName) : ('ERROR: ' + await res.text()));
    } catch(e){ log('FAILED: ' + e.message); }
  }
}
</script></body></html>
)HTML";

static void handleMusicPage() { webServer.send_P(200, "text/html", MUSIC_UPLOAD_HTML); }

static void handleMusicUploadData() {
    HTTPUpload& upload = webServer.upload();
    if (upload.status == UPLOAD_FILE_START) {
        String dirArg = (webServer.hasArg("dir") && webServer.arg("dir") == "cfg") ? "cfg" : "music";
        String fname = sanitizeFilename(webServer.hasArg("name") ? webServer.arg("name") : upload.filename);
        s_upload_active = false; s_upload_ok = false; s_upload_bytes = 0; s_upload_error = "";

        IPAddress targetIp;
        if (!targetIp.fromString(s_3ds_ip_str)) targetIp = IPAddress(192, 168, 4, 2);

        if (s_upload_client.connect(targetIp, TCP_3DS_UPLOAD_PORT, 3000)) {
            s_upload_client.print("POST /upload?dir=" + dirArg + "&name=" + fname +
                                  " HTTP/1.1\r\nHost: " + s_3ds_ip_str + "\r\nConnection: close\r\n\r\n");
            s_upload_active = true;
        } else {
            s_upload_error = "Could not connect to 3DS :8081 (Toggle SD Drop: ON on 3DS)";
        }
    } else if (upload.status == UPLOAD_FILE_WRITE) {
        if (s_upload_active && s_upload_client.connected()) {
            size_t written = s_upload_client.write(upload.buf, upload.currentSize);
            s_upload_bytes += written;
            if (written != upload.currentSize) {
                s_upload_error = "Stream interrupted"; s_upload_active = false; s_upload_client.stop();
            }
        }
    } else if (upload.status == UPLOAD_FILE_END) {
        if (s_upload_active) {
            s_upload_client.flush(); s_upload_client.stop();
            s_upload_active = false; s_upload_ok = true;
        }
    } else if (upload.status == UPLOAD_FILE_ABORTED) {
        if (s_upload_active) { s_upload_client.stop(); s_upload_active = false; }
        s_upload_error = "Upload aborted";
    }
}

static void handleMusicUploadDone() {
    if (s_upload_ok) webServer.send(200, "text/plain", "Uploaded " + String(s_upload_bytes) + " bytes to 3DS");
    else webServer.send(502, "text/plain", s_upload_error.length() ? s_upload_error : "Upload failed");
}

static void handleSpotifyPage() {
    if (webServer.method() == HTTP_POST) {
        s_spotify_client_id = webServer.arg("client_id");
        s_spotify_client_id.trim();
        s_spotify_relay_enabled = (webServer.arg("sp_en") == "1");
        saveSpotifyPreferences();
    }
    String redirectUri = "http://" + ((WiFi.status() == WL_CONNECTED) ? String("jetta3ds.local") : String("192.168.4.1")) + "/callback";
    String authLink = "";
    if (s_spotify_client_id.length() > 0) {
        s_pkce_verifier = generatePkceVerifier();
        String challenge = computePkceChallenge(s_pkce_verifier);
        authLink = String(SPOTIFY_AUTH_URL) +
                   "?response_type=code&client_id=" + s_spotify_client_id +
                   "&scope=user-read-playback-state%20user-modify-playback-state%20user-read-currently-playing" +
                   "&redirect_uri=" + redirectUri +
                   "&code_challenge_method=S256&code_challenge=" + challenge;
    }
    String html = "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
                  "<title>Official Spotify Remote Setup</title>"
                  "<style>body{font-family:sans-serif;background:#0d1320;color:#eef;padding:18px;max-width:620px;margin:auto}"
                  "input[type=text]{width:100%;padding:10px;margin:6px 0 14px;box-sizing:border-box}"
                  "button,a.btn{display:inline-block;padding:12px 18px;background:#1db954;color:#000;border:0;border-radius:6px;font-weight:bold;text-decoration:none}</style></head><body>"
                  "<h2>Official Spotify Web API Remote (PKCE)</h2>"
                  "<form method='POST' action='/spotify'>"
                  "<label>Spotify Client ID:</label><input type='text' name='client_id' value='" + s_spotify_client_id + "'>"
                  "<label><input type='checkbox' name='sp_en' value='1' " + String(s_spotify_relay_enabled ? "checked" : "") + "> Enable ESP32 Spotify Relay (OFF by default)</label><br><br>"
                  "<button type='submit'>Save Settings</button></form>";
    if (authLink.length() > 0) html += "<p><a class='btn' href='" + authLink + "'>Authorize with Official Spotify OAuth</a></p>";
    html += "<p>Token Status: <b>" + String(s_spotify_refresh_token.length() > 0 ? "PAIRED" : "NOT PAIRED") + "</b></p>"
            "<p><a href='/' style='color:#6cf'>Back to Portal</a></p></body></html>";
    webServer.send(200, "text/html", html);
}

static void handleSpotifyCallback() {
    if (!webServer.hasArg("code") || s_spotify_client_id.length() == 0 || s_pkce_verifier.length() == 0) {
        webServer.send(400, "text/plain", "Missing OAuth code or PKCE verifier.");
        return;
    }
    String code = webServer.arg("code");
    String redirectUri = "http://" + ((WiFi.status() == WL_CONNECTED) ? String("jetta3ds.local") : String("192.168.4.1")) + "/callback";
    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;
    if (http.begin(client, SPOTIFY_TOKEN_URL)) {
        http.addHeader("Content-Type", "application/x-www-form-urlencoded");
        String body = "grant_type=authorization_code&code=" + code +
                      "&redirect_uri=" + redirectUri +
                      "&client_id=" + s_spotify_client_id +
                      "&code_verifier=" + s_pkce_verifier;
        if (http.POST(body) == 200) {
            String payload = http.getString();
            s_spotify_access_token  = extractJsonString(payload, "access_token");
            s_spotify_refresh_token = extractJsonString(payload, "refresh_token");
            int32_t expiresIn = extractJsonInt(payload, "expires_in", 3600);
            s_token_expiry_ms = millis() + (uint32_t)((expiresIn > 120 ? expiresIn - 120 : 60) * 1000UL);
            s_spotify_relay_enabled = true;
            saveSpotifyPreferences();
            http.end();
            webServer.send(200, "text/html", "<h3>Spotify Remote Paired!</h3><a href='/'>Back</a>");
            return;
        }
        http.end();
    }
    webServer.send(500, "text/plain", "Spotify token exchange failed.");
}

// =========================================================================
// CORE 0 FREERTOS TASK (Dual-Mode STA + Portal + Spotify + Weather + DTC/Pin)
// =========================================================================

static void manageUpstreamSta() {
    if (WiFi.status() == WL_CONNECTED) {
        if (!s_mdns_started && MDNS.begin(MDNS_HOSTNAME)) {
            MDNS.addService("http", "tcp", 80);
            s_mdns_started = true;
        }
        return;
    }
    s_mdns_started = false;
    uint32_t now = millis();
    if (now - s_last_sta_attempt_ms < 12000) return;
    s_last_sta_attempt_ms = now;

    String targetSsid = "", targetPass = "";
    if (!s_sta_try_hotspot && s_home_ssid.length() > 0) { targetSsid = s_home_ssid; targetPass = s_home_pass; }
    else if (s_hot_ssid.length() > 0) { targetSsid = s_hot_ssid; targetPass = s_hot_pass; }
    else if (s_home_ssid.length() > 0) { targetSsid = s_home_ssid; targetPass = s_home_pass; }
    s_sta_try_hotspot = !s_sta_try_hotspot;
    if (targetSsid.length() > 0) WiFi.begin(targetSsid.c_str(), targetPass.c_str());
}

static void mediaRelayTask(void* param) {
    (void)param;
    udpMedia.begin(UDP_MEDIA_CMD_PORT);

    webServer.on("/", HTTP_GET, handleRootPage);
    webServer.on("/wifi", HTTP_GET, handleWifiPage);
    webServer.on("/wifi", HTTP_POST, handleWifiPage);
    webServer.on("/music", HTTP_GET, handleMusicPage);
    webServer.on("/files", HTTP_GET, handleFilesPage);
    webServer.on("/parked", HTTP_GET, handleParkedPage);
    webServer.on("/parked/pushcfg", HTTP_POST, handleParkedPushCfgPage);
    webServer.on("/parked/test", HTTP_POST, handleParkedTestPage);
    webServer.on("/api/files/list", HTTP_GET, handleApiFilesList);
    webServer.on("/api/files/delete", HTTP_POST, handleApiFilesDelete);
    webServer.on("/api/files/download", HTTP_GET, handleApiFilesDownload);
    webServer.on("/api/upload", HTTP_POST, handleMusicUploadDone, handleMusicUploadData);
    webServer.on("/spotify", HTTP_GET, handleSpotifyPage);
    webServer.on("/spotify", HTTP_POST, handleSpotifyPage);
    webServer.on("/callback", HTTP_GET, handleSpotifyCallback);
    webServer.begin();

    for (;;) {
        webServer.handleClient();
        manageUpstreamSta();

        int pktLen = udpMedia.parsePacket();
        if (pktLen == (int)sizeof(esp32_media_cmd_t)) {
            esp32_media_cmd_t cmdPkt;
            if (udpMedia.read((uint8_t*)&cmdPkt, sizeof(cmdPkt)) == (int)sizeof(cmdPkt)) {
                if (cmdPkt.magic == 0x56574D43 &&
                    cmdPkt.checksum == computeChecksum((const uint8_t*)&cmdPkt, sizeof(cmdPkt) - 2)) {
                    IPAddress srcIp = udpMedia.remoteIP();
                    if (srcIp[0] == 192 && srcIp[1] == 168 && srcIp[2] == 4) s_3ds_ip_str = srcIp.toString();

                    if (cmdPkt.cmd == MEDIA_CMD_DTC_SCAN) {
                        memset(&s_dtc_pkt, 0, sizeof(s_dtc_pkt));
                        s_dtc_pkt.magic = 0x56574454; // 'VWDT'
                        s_dtc_reply_ready = false;
                        s_dtc_scan_pending = true;
                        // Wait briefly for CAN reply on Core 1, then always send result packet
                        vTaskDelay(pdMS_TO_TICKS(220));
                        s_dtc_pkt.checksum = computeChecksum((const uint8_t*)&s_dtc_pkt, sizeof(s_dtc_pkt) - 2);
                        udpMedia.beginPacket(IPAddress(255, 255, 255, 255), UDP_AUX_PORT);
                        udpMedia.write((const uint8_t*)&s_dtc_pkt, sizeof(s_dtc_pkt));
                        udpMedia.endPacket();
                    } else if (cmdPkt.cmd == MEDIA_CMD_DTC_CLEAR) {
                        // On-The-Go Mode 04 clear (2-step confirmed on handheld)
                        s_dtc_clear_pending = true;
                    } else if (cmdPkt.cmd == MEDIA_CMD_SEND_MAPS_PIN) {
                        if (s_has_parked_pin) s_maps_push_pending = true;
                    } else if (cmdPkt.cmd == MEDIA_CMD_WEATHER_CFG) {
                        s_weather_relay_enabled = (cmdPkt.param != 0);
                        saveWeatherPreference();
                        if (s_weather_relay_enabled) s_last_weather_poll_ms = 0;
                    } else if (cmdPkt.cmd != MEDIA_CMD_HELLO) {
                        dispatchSpotifyCommand(cmdPkt.cmd, cmdPkt.param);
                    }
                }
            }
        } else if (pktLen == (int)sizeof(esp32_parked_pin_t)) {
            esp32_parked_pin_t pk;
            if (udpMedia.read((uint8_t*)&pk, sizeof(pk)) == (int)sizeof(pk)) {
                if (pk.magic == 0x5657504B &&
                    pk.checksum == computeChecksum((const uint8_t*)&pk, sizeof(pk) - 2)) {
                    s_parked_lat = (double)pk.lat_e7 / 10000000.0;
                    s_parked_lon = (double)pk.lon_e7 / 10000000.0;
                    s_has_parked_pin = true;
                    saveParkedPinPreferences();
                }
            }
        } else if (pktLen == (int)sizeof(esp32_maps_pin_req_t)) {
            esp32_maps_pin_req_t gp;
            if (udpMedia.read((uint8_t*)&gp, sizeof(gp)) == (int)sizeof(gp)) {
                if (gp.magic == 0x56574750 &&
                    gp.checksum == computeChecksum((const uint8_t*)&gp, sizeof(gp) - 2)) {
                    s_parked_lat = (double)gp.lat_e7 / 10000000.0;
                    s_parked_lon = (double)gp.lon_e7 / 10000000.0;
                    s_has_parked_pin = true;
                    s_parked_trip_name = tripCategoryName(gp.trip_cat);
                    saveParkedPinPreferences();
                    if (gp.push_phone) s_maps_push_pending = true;
                }
            }
        }

        if (s_maps_push_pending) {
            s_maps_push_pending = false;
            pushMapsPinToPhone();
        }

        uint32_t now = millis();
        if (now - s_last_spotify_poll >= 2000) {
            s_last_spotify_poll = now;
            if (s_spotify_relay_enabled) pollSpotifyNowPlaying();
        }
        if (s_weather_relay_enabled && (s_last_weather_poll_ms == 0 || (now - s_last_weather_poll_ms) >= 900000UL)) {
            s_last_weather_poll_ms = now;
            pollLiveWeather();
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void setup() {
    Serial.begin(115200);
    gpsSerial.begin(9600, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);

    memset(&g_packet, 0, sizeof(g_packet));
    g_packet.magic = 0x56574342;
    g_packet.ecu_mv = 14200;
    g_packet.lambda_afr_milli = 1470;
    g_packet.gps_lat_e7 = 302672000;
    g_packet.gps_lon_e7 = -977431000;
    g_packet.gps_heading_deg = 900;

    memset(&g_media_pkt, 0, sizeof(g_media_pkt));
    g_media_pkt.magic = 0x56574D44;
    g_media_pkt.volume_pct = 80;

    loadPreferences();

    WiFi.mode(WIFI_AP_STA);
    WiFi.setAutoReconnect(true);
    WiFi.softAP(AP_SSID, AP_PASS, 1, 0, 4);
    udpTelemetry.begin(UDP_TELEMETRY_PORT);
    setupCAN();

    xTaskCreatePinnedToCore(mediaRelayTask, "mediaRelay", 10240, NULL, 1, NULL, 0);
    Serial.println("[INIT] Pro V3.1 Dual-Mode CAN + GPS + QoL Bridge Ready.");
}

void loop() {
    static char gps_buf[128];
    static int gps_idx = 0;
    while (gpsSerial.available()) {
        char c = gpsSerial.read();
        if (c == '\n' || c == '\r') {
            if (gps_idx > 0) { gps_buf[gps_idx] = '\0'; parseNMEALine(gps_buf); gps_idx = 0; }
        } else if (gps_idx < (int)sizeof(gps_buf) - 1) gps_buf[gps_idx++] = c;
    }

    // Dispatch on-demand OBD-II Mode 03 / Mode 04 frames from Core 1 TWAI owner
    if (s_dtc_scan_pending) {
        s_dtc_scan_pending = false;
        sendObdRequest(0x03);
    }
    if (s_dtc_clear_pending) {
        s_dtc_clear_pending = false;
        sendObdRequest(0x04);
        g_packet.dtc_count = 0;
        g_packet.flags &= ~0x01;
    }

    twai_message_t rx_msg;
    while (twai_receive(&rx_msg, 0) == ESP_OK) {
        processCANMessage(rx_msg);
    }

    uint32_t now = millis();
    if (now - s_last_broadcast >= 20) {
        s_last_broadcast = now;
        g_packet.packet_seq = ++s_seq;
        g_packet.checksum = computeChecksum((const uint8_t*)&g_packet, sizeof(g_packet) - 2);

        udpTelemetry.beginPacket(IPAddress(255, 255, 255, 255), UDP_TELEMETRY_PORT);
        udpTelemetry.write((const uint8_t*)&g_packet, sizeof(g_packet));
        udpTelemetry.endPacket();
    }
}
