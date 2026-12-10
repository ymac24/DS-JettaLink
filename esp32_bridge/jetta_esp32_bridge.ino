/*
 * 2013 VW Jetta SE (2.5L 07K, Automatic) — ESP32 Deep CAN + GPS + Connected Bridge (v3.2_Bluetooth)
 *
 * Board #1 Firmware (Supports BOTH 2-Board & Optional 1-Board Modes!):
 *   - ENABLE_SINGLE_BOARD_BT = 0 (DEFAULT — Recommended 2-Board Setup):
 *       Board #1 handles CAN + GPS + Wi-Fi AP/STA + DTC + Maps Push + Weather + SD Upload.
 *       Board #2 (esp32_bt_audio_node/jetta_esp32_bt_node.ino) handles Classic BT Audio & Calls.
 *   - ENABLE_SINGLE_BOARD_BT = 1 (Optional Single-Board Mode — 2nd ESP32 NOT needed):
 *       Board #1 ALSO runs Classic BT ("VW Jetta 3DS BT") A2DP + AVRCP + HFP + live Mic A/B/C
 *       directly, automatically pausing HTTPS/TLS cloud polling while BT audio/calls are active
 *       to stay safely inside the AITRIP ESP-WROOM-32 520 KB SRAM budget.
 */

// Set to 1 to run Bluetooth Audio & Calls on THIS single ESP32 without a 2nd board!
#define ENABLE_SINGLE_BOARD_BT 0

#include <WiFi.h>
#include <WiFiUdp.h>
#include <WiFiClientSecure.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <HTTPClient.h>
#include "mbedtls/sha256.h"
#include "driver/twai.h"
#if ENABLE_SINGLE_BOARD_BT
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_bt_device.h"
#include "esp_gap_bt_api.h"
#include "esp_a2dp_api.h"
#include "esp_avrc_api.h"
#include "esp_hf_client_api.h"
#include "driver/i2s.h"
#endif

const char* AP_SSID = "VW_JETTA_CAN";
const char* AP_PASS = "volkswagen";
const char* MDNS_HOSTNAME = "jetta3ds";

const uint16_t UDP_TELEMETRY_PORT  = 35555;
const uint16_t UDP_MEDIA_META_PORT = 35556;
const uint16_t UDP_MEDIA_CMD_PORT  = 35557;
const uint16_t UDP_AUX_PORT        = 35558; // DTC ('VWDT') & Live Weather ('VWWX')
const uint16_t BT_UDP_AUDIO_RX_PORT = 35560; // v3.2 BT ADPCM Audio -> 3DS ('VWBA')
const uint16_t BT_UDP_MIC_TX_PORT   = 35561; // v3.2 3DS Mic Uplink -> ESP32 ('VWBU')
const uint16_t BT_UDP_CTRL_PORT     = 35562; // v3.2 BT Meta/Calls/Cmds ('VWBM','VWBC','VWBT')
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
// v3.2_BLUETOOTH OPTIONAL SINGLE-BOARD BT ENGINE (ENABLE_SINGLE_BOARD_BT)
// When ENABLE_SINGLE_BOARD_BT == 0 (Default), a separate Board #2 handles BT.
// When ENABLE_SINGLE_BOARD_BT == 1, THIS single ESP32 handles Classic BT too!
// =========================================================================

#define BT_MAGIC_AUDIO_RX 0x56574241UL // 'VWBA'
#define BT_MAGIC_MIC_TX   0x56574255UL // 'VWBU'
#define BT_MAGIC_META     0x5657424DUL // 'VWBM'
#define BT_MAGIC_CALL     0x56574243UL // 'VWBC'
#define BT_MAGIC_CMD      0x56574254UL // 'VWBT'
#define BT_AUDIO_FLAG_CALL_MONO 0x01

enum Bt1MicMode : uint8_t {
    BT1_MIC_3DS        = 0,
    BT1_MIC_ESP32_I2S  = 1,
    BT1_MIC_PHONE_CTRL = 2
};

enum Bt1CallState : uint8_t {
    BT1_CALL_IDLE     = 0,
    BT1_CALL_INCOMING = 1,
    BT1_CALL_DIALING  = 2,
    BT1_CALL_ACTIVE   = 3
};

enum Bt1CmdId : uint8_t {
    BT1_CMD_HELLO          = 0,
    BT1_CMD_PLAY_PAUSE     = 1,
    BT1_CMD_NEXT           = 2,
    BT1_CMD_PREV           = 3,
    BT1_CMD_VOL_UP         = 4,
    BT1_CMD_VOL_DOWN       = 5,
    BT1_CMD_ANSWER         = 6,
    BT1_CMD_DECLINE_HANGUP = 7,
    BT1_CMD_REDIAL         = 8,
    BT1_CMD_MUTE_TOGGLE    = 9,
    BT1_CMD_SET_MIC_MODE   = 10,
    BT1_CMD_CLEAR_BONDS    = 11
};

#pragma pack(push, 1)
typedef struct {
    uint32_t magic;
    uint16_t seq;
    uint8_t  flags;
    uint8_t  channels;
    uint16_t sample_rate;
    uint16_t payload_len;
    int16_t  pred_l;
    int8_t   idx_l;
    int16_t  pred_r;
    int8_t   idx_r;
    uint8_t  data[512];
    uint16_t checksum;
} bt1_audio_packet_t;

typedef struct {
    uint32_t magic;
    uint16_t seq;
    uint16_t sample_rate;
    uint16_t payload_len;
    int16_t  pred;
    int8_t   idx;
    uint8_t  flags;
    uint8_t  data[256];
    uint16_t checksum;
} bt1_mic_uplink_packet_t;

typedef struct {
    uint32_t magic;
    uint8_t  connected;
    uint8_t  playing;
    uint8_t  volume_pct;
    uint8_t  flags;
    uint16_t seq;
    uint32_t progress_ms;
    uint32_t duration_ms;
    char     title[64];
    char     artist[64];
    char     album[64];
    uint16_t checksum;
} bt1_meta_packet_t;

typedef struct {
    uint32_t magic;
    uint8_t  call_state;
    uint8_t  active_mic_mode;
    uint8_t  muted;
    uint8_t  audio_connected;
    uint16_t call_duration_sec;
    uint16_t seq;
    char     caller_id[64];
    char     caller_name[64];
    uint16_t checksum;
} bt1_call_packet_t;

typedef struct {
    uint32_t magic;
    uint8_t  cmd;
    uint8_t  param;
    uint16_t seq;
    uint16_t checksum;
} bt1_cmd_packet_t;
#pragma pack(pop)

#if ENABLE_SINGLE_BOARD_BT
#define BT1_DEVICE_NAME    "VW Jetta 3DS BT"
#define BT1_I2S_MIC_SCK    26
#define BT1_I2S_MIC_WS     25
#define BT1_I2S_MIC_SD     33
#define BT1_I2S_MIC_PORT   I2S_NUM_1

static WiFiUDP s_bt1_udp_audio;
static WiFiUDP s_bt1_udp_mic;
static WiFiUDP s_bt1_udp_ctrl;

static volatile bool     s_bt1_a2dp_conn   = false;
static volatile bool     s_bt1_a2dp_stream = false;
static volatile bool     s_bt1_avrc_play   = false;
static volatile uint8_t  s_bt1_vol_pct     = 80;
static volatile uint8_t  s_bt1_call_state  = BT1_CALL_IDLE;
static volatile uint8_t  s_bt1_mic_mode    = BT1_MIC_3DS;
static volatile bool     s_bt1_mic_muted   = false;
static volatile bool     s_bt1_hfp_conn    = false;
static volatile bool     s_bt1_hfp_audio   = false;
static volatile uint32_t s_bt1_call_start  = 0;

static char s_bt1_title[64]     = "Not Connected";
static char s_bt1_artist[64]    = "Pair VW Jetta 3DS BT";
static char s_bt1_album[64]     = "";
static char s_bt1_caller_id[64] = "Unknown Caller";
static esp_bd_addr_t s_bt1_hfp_bda = {0};
static bool          s_bt1_has_hfp_bda = false;
static bool          s_bt1_i2s_mic_on  = false;
static uint8_t       s_bt1_avrc_tl     = 0;
static uint16_t      s_bt1_audio_seq   = 0;
static uint16_t      s_bt1_meta_seq    = 0;
static uint16_t      s_bt1_call_seq    = 0;

static const int8_t s_bt1_ima_idx[16] = { -1,-1,-1,-1,2,4,6,8,-1,-1,-1,-1,2,4,6,8 };
static const uint16_t s_bt1_ima_step[89] = {
    7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,
    97,107,118,130,143,157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,
    658,724,796,876,963,1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,
    3327,3660,4026,4428,4871,5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,
    13899,15289,16818,18500,20350,22385,24623,27086,29794,32767
};

typedef struct { int32_t pred; int8_t idx; } bt1_ima_t;
static bt1_ima_t s_bt1_enc_l = {0,0}, s_bt1_enc_r = {0,0}, s_bt1_sco_enc = {0,0};

#define BT1_SCO_RING_LEN 4096
static int16_t           s_bt1_sco_ring[BT1_SCO_RING_LEN];
static volatile uint32_t s_bt1_sco_wr = 0, s_bt1_sco_rd = 0;
static portMUX_TYPE      s_bt1_mux = portMUX_INITIALIZER_UNLOCKED;

static inline uint8_t bt1ImaEncode(int16_t s, bt1_ima_t* st) {
    int32_t step = s_bt1_ima_step[st->idx], diff = (int32_t)s - st->pred;
    uint8_t nib = 0; if (diff < 0) { nib = 8; diff = -diff; }
    int32_t delta = step >> 3;
    if (diff >= step) { nib |= 4; diff -= step; delta += step; }
    if (diff >= (step >> 1)) { nib |= 2; diff -= (step >> 1); delta += (step >> 1); }
    if (diff >= (step >> 2)) { nib |= 1; delta += (step >> 2); }
    st->pred += (nib & 8) ? -delta : delta;
    if (st->pred > 32767) st->pred = 32767; if (st->pred < -32768) st->pred = -32768;
    int ni = st->idx + s_bt1_ima_idx[nib];
    st->idx = (int8_t)(ni < 0 ? 0 : (ni > 88 ? 88 : ni));
    return nib & 0x0F;
}

static inline int16_t bt1ImaDecode(uint8_t nib, bt1_ima_t* st) {
    int32_t step = s_bt1_ima_step[st->idx], delta = step >> 3;
    if (nib & 4) delta += step; if (nib & 2) delta += (step >> 1); if (nib & 1) delta += (step >> 2);
    st->pred += (nib & 8) ? -delta : delta;
    if (st->pred > 32767) st->pred = 32767; if (st->pred < -32768) st->pred = -32768;
    int ni = st->idx + s_bt1_ima_idx[nib & 0x0F];
    st->idx = (int8_t)(ni < 0 ? 0 : (ni > 88 ? 88 : ni));
    return (int16_t)st->pred;
}

static IPAddress bt1TargetIp() {
    IPAddress ip;
    if (ip.fromString(s_3ds_ip_str)) return ip;
    return IPAddress(192, 168, 4, 2);
}

static void bt1PushMicSample(int16_t s) {
    portENTER_CRITICAL(&s_bt1_mux);
    uint32_t nx = (s_bt1_sco_wr + 1) % BT1_SCO_RING_LEN;
    if (nx == s_bt1_sco_rd) s_bt1_sco_rd = (s_bt1_sco_rd + 1) % BT1_SCO_RING_LEN;
    s_bt1_sco_ring[s_bt1_sco_wr] = s;
    s_bt1_sco_wr = nx;
    portEXIT_CRITICAL(&s_bt1_mux);
}

static void bt1ClearMicRing() {
    portENTER_CRITICAL(&s_bt1_mux);
    s_bt1_sco_wr = s_bt1_sco_rd = 0;
    portEXIT_CRITICAL(&s_bt1_mux);
}

static void bt1StopI2sMic() {
    if (!s_bt1_i2s_mic_on) return;
    i2s_driver_uninstall(BT1_I2S_MIC_PORT);
    s_bt1_i2s_mic_on = false;
}

static void bt1StartI2sMic() {
    if (s_bt1_i2s_mic_on) return;
    i2s_config_t cfg = {};
    cfg.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX);
    cfg.sample_rate = 8000;
    cfg.bits_per_sample = I2S_BITS_PER_SAMPLE_32BIT;
    cfg.channel_format = I2S_CHANNEL_FMT_ONLY_LEFT;
    cfg.communication_format = I2S_COMM_FORMAT_STAND_I2S;
    cfg.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;
    cfg.dma_buf_count = 4; cfg.dma_buf_len = 128;
    i2s_pin_config_t pins = {};
    pins.bck_io_num = BT1_I2S_MIC_SCK; pins.ws_io_num = BT1_I2S_MIC_WS;
    pins.data_out_num = I2S_PIN_NO_CHANGE; pins.data_in_num = BT1_I2S_MIC_SD;
    if (i2s_driver_install(BT1_I2S_MIC_PORT, &cfg, 0, NULL) == ESP_OK) {
        i2s_set_pin(BT1_I2S_MIC_PORT, &pins);
        s_bt1_i2s_mic_on = true;
    }
}

static void bt1ApplyMicModeLive(uint8_t mode) {
    if (mode > BT1_MIC_PHONE_CTRL) mode = BT1_MIC_3DS;
    s_bt1_mic_mode = mode;
    bt1ClearMicRing();
    if (mode == BT1_MIC_3DS) {
        bt1StopI2sMic();
        if (s_bt1_hfp_conn && s_bt1_has_hfp_bda && !s_bt1_hfp_audio && s_bt1_call_state != BT1_CALL_IDLE)
            esp_hf_client_connect_audio(s_bt1_hfp_bda);
    } else if (mode == BT1_MIC_ESP32_I2S) {
        bt1StartI2sMic();
        if (s_bt1_hfp_conn && s_bt1_has_hfp_bda && !s_bt1_hfp_audio && s_bt1_call_state != BT1_CALL_IDLE)
            esp_hf_client_connect_audio(s_bt1_hfp_bda);
    } else {
        bt1StopI2sMic();
        if (s_bt1_hfp_conn && s_bt1_has_hfp_bda && s_bt1_hfp_audio)
            esp_hf_client_disconnect_audio(s_bt1_hfp_bda);
    }
}

static void bt1A2dpDataCb(const uint8_t* data, uint32_t len) {
    if (!data || len < 4) return;
    if (s_bt1_call_state == BT1_CALL_ACTIVE && s_bt1_hfp_audio) return;
    const int16_t* pcm = (const int16_t*)data;
    uint32_t frames = len / 4, idx = 0;
    IPAddress dst = bt1TargetIp();
    while (idx < frames) {
        uint32_t ch = frames - idx; if (ch > 512) ch = 512;
        bt1_audio_packet_t pkt;
        pkt.magic = BT_MAGIC_AUDIO_RX; pkt.seq = ++s_bt1_audio_seq; pkt.flags = 0;
        pkt.channels = 2; pkt.sample_rate = 44100; pkt.payload_len = (uint16_t)ch;
        pkt.pred_l = (int16_t)s_bt1_enc_l.pred; pkt.idx_l = s_bt1_enc_l.idx;
        pkt.pred_r = (int16_t)s_bt1_enc_r.pred; pkt.idx_r = s_bt1_enc_r.idx;
        for (uint32_t i = 0; i < ch; i++) {
            uint8_t nl = bt1ImaEncode(pcm[(idx + i) * 2], &s_bt1_enc_l);
            uint8_t nr = bt1ImaEncode(pcm[(idx + i) * 2 + 1], &s_bt1_enc_r);
            pkt.data[i] = (uint8_t)((nr << 4) | (nl & 0x0F));
        }
        if (ch < 512) memset(&pkt.data[ch], 0, 512 - ch);
        pkt.checksum = computeChecksum((const uint8_t*)&pkt, sizeof(pkt) - 2);
        s_bt1_udp_audio.beginPacket(dst, BT_UDP_AUDIO_RX_PORT);
        s_bt1_udp_audio.write((const uint8_t*)&pkt, sizeof(pkt));
        s_bt1_udp_audio.endPacket();
        idx += ch;
    }
}

static void bt1A2dpEvtCb(esp_a2d_cb_event_t ev, esp_a2d_cb_param_t* p) {
    if (ev == ESP_A2D_CONNECTION_STATE_EVT) {
        s_bt1_a2dp_conn = (p->conn_stat.state == ESP_A2D_CONNECTION_STATE_CONNECTED);
        if (!s_bt1_a2dp_conn) { s_bt1_a2dp_stream = false; s_bt1_avrc_play = false; snprintf(s_bt1_title, 64, "Not Connected"); }
        else { snprintf(s_bt1_title, 64, "Phone Connected"); snprintf(s_bt1_artist, 64, "Single-Board BT Ready"); }
    } else if (ev == ESP_A2D_AUDIO_STATE_EVT) {
        s_bt1_a2dp_stream = (p->audio_stat.state == ESP_A2D_AUDIO_STATE_STARTED);
        s_bt1_avrc_play = s_bt1_a2dp_stream;
        if (s_bt1_a2dp_stream) { s_bt1_enc_l = {0,0}; s_bt1_enc_r = {0,0}; }
    }
}

static void bt1AvrcEvtCb(esp_avrc_ct_cb_event_t ev, esp_avrc_ct_cb_param_t* p) {
    if (ev == ESP_AVRC_CT_CONNECTION_STATE_EVT && p->conn_stat.connected) {
        esp_avrc_ct_send_register_notification_cmd((++s_bt1_avrc_tl)&0x0F, ESP_AVRC_RN_TRACK_CHANGE, 0);
        esp_avrc_ct_send_metadata_cmd((++s_bt1_avrc_tl)&0x0F, ESP_AVRC_MD_ATTR_TITLE|ESP_AVRC_MD_ATTR_ARTIST|ESP_AVRC_MD_ATTR_ALBUM);
    } else if (ev == ESP_AVRC_CT_METADATA_RSP_EVT && p->meta_rsp.attr_text) {
        int n = p->meta_rsp.attr_length > 63 ? 63 : p->meta_rsp.attr_length;
        if (p->meta_rsp.attr_id == ESP_AVRC_MD_ATTR_TITLE) { memcpy(s_bt1_title, p->meta_rsp.attr_text, n); s_bt1_title[n] = '\0'; }
        else if (p->meta_rsp.attr_id == ESP_AVRC_MD_ATTR_ARTIST) { memcpy(s_bt1_artist, p->meta_rsp.attr_text, n); s_bt1_artist[n] = '\0'; }
        else if (p->meta_rsp.attr_id == ESP_AVRC_MD_ATTR_ALBUM) { memcpy(s_bt1_album, p->meta_rsp.attr_text, n); s_bt1_album[n] = '\0'; }
    } else if (ev == ESP_AVRC_CT_CHANGE_NOTIFY_EVT && p->change_ntf.event_id == ESP_AVRC_RN_TRACK_CHANGE) {
        esp_avrc_ct_send_register_notification_cmd((++s_bt1_avrc_tl)&0x0F, ESP_AVRC_RN_TRACK_CHANGE, 0);
        esp_avrc_ct_send_metadata_cmd((++s_bt1_avrc_tl)&0x0F, ESP_AVRC_MD_ATTR_TITLE|ESP_AVRC_MD_ATTR_ARTIST|ESP_AVRC_MD_ATTR_ALBUM);
    }
}

static void bt1HfpInCb(const uint8_t* buf, uint32_t len) {
    if (!buf || len < 2 || s_bt1_mic_mode == BT1_MIC_PHONE_CTRL) return;
    const int16_t* pcm = (const int16_t*)buf;
    uint32_t sc = len / 2, idx = 0; IPAddress dst = bt1TargetIp();
    while (idx < sc) {
        uint32_t ch = sc - idx; if (ch > 512) ch = 512; uint32_t pairs = (ch + 1) / 2;
        bt1_audio_packet_t pkt;
        pkt.magic = BT_MAGIC_AUDIO_RX; pkt.seq = ++s_bt1_audio_seq; pkt.flags = BT_AUDIO_FLAG_CALL_MONO;
        pkt.channels = 1; pkt.sample_rate = 8000; pkt.payload_len = (uint16_t)pairs;
        pkt.pred_l = (int16_t)s_bt1_sco_enc.pred; pkt.idx_l = s_bt1_sco_enc.idx; pkt.pred_r = 0; pkt.idx_r = 0;
        for (uint32_t i = 0; i < pairs; i++) {
            int16_t s0 = pcm[idx + i * 2], s1 = (idx + i * 2 + 1 < sc) ? pcm[idx + i * 2 + 1] : s0;
            pkt.data[i] = (uint8_t)((bt1ImaEncode(s1, &s_bt1_sco_enc) << 4) | bt1ImaEncode(s0, &s_bt1_sco_enc));
        }
        if (pairs < 512) memset(&pkt.data[pairs], 0, 512 - pairs);
        pkt.checksum = computeChecksum((const uint8_t*)&pkt, sizeof(pkt) - 2);
        s_bt1_udp_audio.beginPacket(dst, BT_UDP_AUDIO_RX_PORT);
        s_bt1_udp_audio.write((const uint8_t*)&pkt, sizeof(pkt));
        s_bt1_udp_audio.endPacket();
        idx += ch;
    }
}

static uint32_t bt1HfpOutCb(uint8_t* buf, uint32_t len) {
    if (!buf || !len) return 0;
    if (s_bt1_mic_muted || s_bt1_mic_mode == BT1_MIC_PHONE_CTRL || s_bt1_call_state != BT1_CALL_ACTIVE) {
        memset(buf, 0, len); return len;
    }
    int16_t* out = (int16_t*)buf; uint32_t ws = len / 2;
    portENTER_CRITICAL(&s_bt1_mux);
    for (uint32_t i = 0; i < ws; i++) {
        if (s_bt1_sco_rd != s_bt1_sco_wr) { out[i] = s_bt1_sco_ring[s_bt1_sco_rd]; s_bt1_sco_rd = (s_bt1_sco_rd + 1) % BT1_SCO_RING_LEN; }
        else out[i] = 0;
    }
    portEXIT_CRITICAL(&s_bt1_mux);
    return len;
}

static void bt1HfpEvtCb(esp_hf_client_cb_event_t ev, esp_hf_client_cb_param_t* p) {
    if (ev == ESP_HF_CLIENT_CONNECTION_STATE_EVT) {
        s_bt1_hfp_conn = (p->conn_stat.state == ESP_HF_CLIENT_CONNECTION_STATE_SLC_CONNECTED ||
                          p->conn_stat.state == ESP_HF_CLIENT_CONNECTION_STATE_CONNECTED);
        if (s_bt1_hfp_conn) { memcpy(s_bt1_hfp_bda, p->conn_stat.remote_bda, sizeof(esp_bd_addr_t)); s_bt1_has_hfp_bda = true; }
        else { s_bt1_has_hfp_bda = false; s_bt1_hfp_audio = false; s_bt1_call_state = BT1_CALL_IDLE; bt1StopI2sMic(); }
    } else if (ev == ESP_HF_CLIENT_AUDIO_STATE_EVT) {
        bool up = (p->audio_stat.state == ESP_HF_CLIENT_AUDIO_STATE_CONNECTED ||
                   p->audio_stat.state == ESP_HF_CLIENT_AUDIO_STATE_CONNECTED_MSBC);
        s_bt1_hfp_audio = up; s_bt1_sco_enc = {0,0}; bt1ClearMicRing();
        if (up && s_bt1_mic_mode == BT1_MIC_ESP32_I2S) bt1StartI2sMic();
        if (!up) bt1StopI2sMic();
    } else if (ev == ESP_HF_CLIENT_CIND_CALL_EVT) {
        if (p->call.status == ESP_HF_CALL_STATUS_CALL_IN_PROGRESS) { s_bt1_call_state = BT1_CALL_ACTIVE; s_bt1_call_start = millis(); bt1ApplyMicModeLive(s_bt1_mic_mode); }
        else { s_bt1_call_state = BT1_CALL_IDLE; s_bt1_mic_muted = false; bt1StopI2sMic(); bt1ClearMicRing(); snprintf(s_bt1_caller_id, 64, "Unknown Caller"); }
    } else if (ev == ESP_HF_CLIENT_CIND_CALL_SETUP_EVT) {
        if (p->call_setup.status == ESP_HF_CALL_SETUP_STATUS_INCOMING) s_bt1_call_state = BT1_CALL_INCOMING;
        else if (p->call_setup.status == ESP_HF_CALL_SETUP_STATUS_OUTGOING_DIALING || p->call_setup.status == ESP_HF_CALL_SETUP_STATUS_OUTGOING_ALERTING) s_bt1_call_state = BT1_CALL_DIALING;
        else if (s_bt1_call_state != BT1_CALL_ACTIVE) s_bt1_call_state = BT1_CALL_IDLE;
    } else if (ev == ESP_HF_CLIENT_CLIP_EVT && p->clip.number) {
        strncpy(s_bt1_caller_id, p->clip.number, 63); s_bt1_caller_id[63] = '\0';
    }
}

static void bt1ClearBonds() {
    int n = esp_bt_gap_get_bond_device_num();
    if (n > 0) {
        esp_bd_addr_t* lst = (esp_bd_addr_t*)malloc(n * sizeof(esp_bd_addr_t));
        if (lst) { if (esp_bt_gap_get_bond_device_list(&n, lst) == ESP_OK) for (int i=0;i<n;i++) esp_bt_gap_remove_bond_device(lst[i]); free(lst); }
    }
}

static void bt1Begin() {
    s_bt1_udp_audio.begin(BT_UDP_AUDIO_RX_PORT);
    s_bt1_udp_mic.begin(BT_UDP_MIC_TX_PORT);
    s_bt1_udp_ctrl.begin(BT_UDP_CTRL_PORT);
    btStart(); esp_bluedroid_init(); esp_bluedroid_enable();
    esp_bt_dev_set_device_name(BT1_DEVICE_NAME);
    esp_avrc_ct_init(); esp_avrc_ct_register_callback(bt1AvrcEvtCb);
    esp_a2d_register_callback(bt1A2dpEvtCb); esp_a2d_sink_register_data_callback(bt1A2dpDataCb); esp_a2d_sink_init();
    esp_hf_client_register_callback(bt1HfpEvtCb); esp_hf_client_register_data_callback(bt1HfpInCb, bt1HfpOutCb); esp_hf_client_init();
    esp_bt_io_cap_t ioc = ESP_BT_IO_CAP_NONE; esp_bt_gap_set_security_param(ESP_BT_SP_IOCAP_MODE, &ioc, sizeof(ioc));
    esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
}

static void bt1PollLoop() {
    static uint32_t s_last_bt1_tx = 0;
    int clen = s_bt1_udp_ctrl.parsePacket();
    if (clen == (int)sizeof(bt1_cmd_packet_t)) {
        bt1_cmd_packet_t cmd;
        if (s_bt1_udp_ctrl.read((uint8_t*)&cmd, sizeof(cmd)) == (int)sizeof(cmd) &&
            cmd.magic == BT_MAGIC_CMD && cmd.checksum == computeChecksum((const uint8_t*)&cmd, sizeof(cmd) - 2)) {
            IPAddress sip = s_bt1_udp_ctrl.remoteIP();
            if (sip[0] == 192 && sip[1] == 168 && sip[2] == 4) s_3ds_ip_str = sip.toString();
            if (cmd.cmd == BT1_CMD_PLAY_PAUSE) { uint8_t k = s_bt1_avrc_play ? ESP_AVRC_PT_CMD_PAUSE : ESP_AVRC_PT_CMD_PLAY; esp_avrc_ct_send_passthrough_cmd((++s_bt1_avrc_tl)&0xF, k, 0); esp_avrc_ct_send_passthrough_cmd((++s_bt1_avrc_tl)&0xF, k, 1); }
            else if (cmd.cmd == BT1_CMD_NEXT) { esp_avrc_ct_send_passthrough_cmd((++s_bt1_avrc_tl)&0xF, ESP_AVRC_PT_CMD_FORWARD, 0); esp_avrc_ct_send_passthrough_cmd((++s_bt1_avrc_tl)&0xF, ESP_AVRC_PT_CMD_FORWARD, 1); }
            else if (cmd.cmd == BT1_CMD_PREV) { esp_avrc_ct_send_passthrough_cmd((++s_bt1_avrc_tl)&0xF, ESP_AVRC_PT_CMD_BACKWARD, 0); esp_avrc_ct_send_passthrough_cmd((++s_bt1_avrc_tl)&0xF, ESP_AVRC_PT_CMD_BACKWARD, 1); }
            else if (cmd.cmd == BT1_CMD_VOL_UP) { s_bt1_vol_pct = (s_bt1_vol_pct <= 90) ? s_bt1_vol_pct + 10 : 100; }
            else if (cmd.cmd == BT1_CMD_VOL_DOWN) { s_bt1_vol_pct = (s_bt1_vol_pct >= 10) ? s_bt1_vol_pct - 10 : 0; }
            else if (cmd.cmd == BT1_CMD_ANSWER && s_bt1_hfp_conn) esp_hf_client_answer_call();
            else if (cmd.cmd == BT1_CMD_DECLINE_HANGUP && s_bt1_hfp_conn) esp_hf_client_reject_call();
            else if (cmd.cmd == BT1_CMD_REDIAL && s_bt1_hfp_conn) esp_hf_client_redial();
            else if (cmd.cmd == BT1_CMD_MUTE_TOGGLE) { s_bt1_mic_muted = !s_bt1_mic_muted; }
            else if (cmd.cmd == BT1_CMD_SET_MIC_MODE) bt1ApplyMicModeLive(cmd.param);
            else if (cmd.cmd == BT1_CMD_CLEAR_BONDS) bt1ClearBonds();
        }
    }
    int mlen = s_bt1_udp_mic.parsePacket();
    while (mlen > 0) {
        if (mlen == (int)sizeof(bt1_mic_uplink_packet_t)) {
            bt1_mic_uplink_packet_t up;
            if (s_bt1_udp_mic.read((uint8_t*)&up, sizeof(up)) == (int)sizeof(up) &&
                up.magic == BT_MAGIC_MIC_TX && up.checksum == computeChecksum((const uint8_t*)&up, sizeof(up) - 2) &&
                s_bt1_mic_mode == BT1_MIC_3DS && !s_bt1_mic_muted && s_bt1_call_state == BT1_CALL_ACTIVE) {
                bt1_ima_t d = { up.pred, up.idx }; uint16_t n = up.payload_len > 256 ? 256 : up.payload_len;
                for (uint16_t i = 0; i < n; i++) { bt1PushMicSample(bt1ImaDecode(up.data[i] & 0x0F, &d)); bt1PushMicSample(bt1ImaDecode((up.data[i] >> 4) & 0x0F, &d)); }
            }
        } else s_bt1_udp_mic.flush();
        mlen = s_bt1_udp_mic.parsePacket();
    }
    if (s_bt1_mic_mode == BT1_MIC_ESP32_I2S && s_bt1_i2s_mic_on && !s_bt1_mic_muted && s_bt1_call_state == BT1_CALL_ACTIVE) {
        int32_t raw[64]; size_t br = 0;
        if (i2s_read(BT1_I2S_MIC_PORT, raw, sizeof(raw), &br, 0) == ESP_OK && br > 0) {
            for (uint32_t i = 0; i < br / 4; i++) bt1PushMicSample((int16_t)(raw[i] >> 14));
        }
    }
    uint32_t now = millis();
    if ((now - s_last_bt1_tx) >= (s_bt1_call_state != BT1_CALL_IDLE ? 100 : 250)) {
        s_last_bt1_tx = now;
        IPAddress dst = bt1TargetIp();
        bt1_meta_packet_t m; memset(&m, 0, sizeof(m));
        m.magic = BT_MAGIC_META; m.connected = s_bt1_a2dp_conn ? 1 : 0; m.playing = (s_bt1_avrc_play || s_bt1_a2dp_stream) ? 1 : 0;
        m.volume_pct = s_bt1_vol_pct; m.flags = s_bt1_a2dp_stream ? 1 : 0; m.seq = ++s_bt1_meta_seq;
        strncpy(m.title, s_bt1_title, 63); strncpy(m.artist, s_bt1_artist, 63); strncpy(m.album, s_bt1_album, 63);
        m.checksum = computeChecksum((const uint8_t*)&m, sizeof(m) - 2);
        s_bt1_udp_ctrl.beginPacket(dst, BT_UDP_CTRL_PORT); s_bt1_udp_ctrl.write((const uint8_t*)&m, sizeof(m)); s_bt1_udp_ctrl.endPacket();

        bt1_call_packet_t c; memset(&c, 0, sizeof(c));
        c.magic = BT_MAGIC_CALL; c.call_state = s_bt1_call_state; c.active_mic_mode = s_bt1_mic_mode;
        c.muted = s_bt1_mic_muted ? 1 : 0; c.audio_connected = s_bt1_hfp_audio ? 1 : 0;
        c.call_duration_sec = (s_bt1_call_state == BT1_CALL_ACTIVE) ? (uint16_t)((now - s_bt1_call_start) / 1000UL) : 0;
        c.seq = ++s_bt1_call_seq; strncpy(c.caller_id, s_bt1_caller_id, 63);
        c.checksum = computeChecksum((const uint8_t*)&c, sizeof(c) - 2);
        s_bt1_udp_ctrl.beginPacket(dst, BT_UDP_CTRL_PORT); s_bt1_udp_ctrl.write((const uint8_t*)&c, sizeof(c)); s_bt1_udp_ctrl.endPacket();
    }
}

static bool isSingleBoardBtBusy() { return (s_bt1_a2dp_stream || s_bt1_call_state != BT1_CALL_IDLE); }
#else
static bool isSingleBoardBtBusy() { return false; }
#endif

// =========================================================================
// WEB PORTAL ROUTES (/, /bt, /wifi, /music, /files, /parked, /spotify)
// =========================================================================

static void handleRootPage() {
    String staState = (WiFi.status() == WL_CONNECTED)
        ? ("CONNECTED to " + WiFi.SSID() + " (" + WiFi.localIP().toString() + ")")
        : "OFFLINE (AP Only)";
    String btModeStr = ENABLE_SINGLE_BOARD_BT
        ? "Single-Board Classic BT Enabled (No 2nd ESP32 Required)"
        : "2-Board Recommended Mode (2nd ESP32 Optional via ENABLE_SINGLE_BOARD_BT)";
    String html = "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
                  "<title>VW Jetta 3DS v3.2_Bluetooth Bridge</title>"
                  "<style>body{font-family:sans-serif;background:#0d1320;color:#eef;padding:18px;max-width:640px;margin:auto}"
                  "a.btn{display:block;padding:14px;margin:10px 0;background:#1a65c0;color:#fff;text-decoration:none;border-radius:8px;font-weight:bold}"
                  ".card{background:#162033;padding:14px;border-radius:8px;margin-bottom:14px}</style></head><body>"
                  "<h2>VW Jetta 3DS v3.2_Bluetooth Bridge</h2>"
                  "<div class='card'><b>SoftAP (3DS):</b> VW_JETTA_CAN (192.168.4.1)<br>"
                  "<b>Detected 3DS IP:</b> " + s_3ds_ip_str + "<br>"
                  "<b>Bluetooth Architecture:</b> " + btModeStr + "<br>"
                  "<b>Upstream STA:</b> " + staState + "<br>"
                  "<b>Spotify Relay:</b> " + String(s_spotify_relay_enabled ? "ENABLED" : "OFF (Default)") + "<br>"
                  "<b>Live Weather Fusion:</b> " + String(s_weather_relay_enabled ? "ENABLED" : "OFF (Default)") + "</div>"
                  "<a class='btn' style='background:#0f766e' href='/bt'>0. Bluetooth Phone Audio, Calls &amp; Mic Setup</a>"
                  "<a class='btn' href='/music'>1. Wireless DRM-Free Music Uploader (to 3DS SD)</a>"
                  "<a class='btn' href='/files'>2. Unified Wireless SD File &amp; cameras.csv Manager</a>"
                  "<a class='btn' href='/parked'>3. Last Parked GPS Pin (Google / Apple Maps)</a>"
                  "<a class='btn' href='/spotify'>4. Official Spotify Remote Setup (OAuth PKCE)</a>"
                  "<a class='btn' href='/wifi'>5. Home Wi-Fi &amp; Phone Hotspot Auto-Join</a>"
                  "</body></html>";
    webServer.send(200, "text/html", html);
}

static void handleBtPage() {
    String html = "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
                  "<title>Bluetooth Audio &amp; Calls Status</title>"
                  "<style>body{font-family:sans-serif;background:#0d1320;color:#eef;padding:18px;max-width:600px;margin:auto}"
                  ".card{background:#162033;padding:14px;border-radius:8px;margin-bottom:14px}"
                  "button{padding:12px 16px;background:#c03030;color:#fff;border:0;border-radius:6px;font-weight:bold;cursor:pointer}</style></head><body>"
                  "<h2>v3.2_Bluetooth Audio, Media &amp; Call Routing</h2>";
#if ENABLE_SINGLE_BOARD_BT
    const char* micNames[3] = { "Mic A: 3DS Built-in Mic", "Mic B: ESP32 INMP441 I2S", "Mic C: Phone Handoff" };
    html += "<div class='card'><b>Mode:</b> Single-Board Classic BT Active on Board #1<br>"
            "<b>BT Name:</b> " BT1_DEVICE_NAME "<br>"
            "<b>A2DP Phone:</b> " + String(s_bt1_a2dp_conn ? "Connected" : "Waiting") + " (" + String(s_bt1_title) + ")<br>"
            "<b>HFP Calls:</b> " + String(s_bt1_hfp_conn ? "Connected" : "Waiting") + "<br>"
            "<b>Active Mic:</b> " + String(micNames[s_bt1_mic_mode % 3]) + "<br>"
            "<b>Cloud TLS Pause Guard:</b> " + String(isSingleBoardBtBusy() ? "ACTIVE (BT Priority)" : "Idle") + "</div>"
            "<form method='POST' action='/bt/clear'><button type='submit'>Clear Bluetooth Pairings</button></form>";
#else
    html += "<div class='card'><b>Mode:</b> 2-Board Mode Active (ENABLE_SINGLE_BOARD_BT = 0)<br>"
            "<b>Board #1:</b> Handles CAN + GPS + Wi-Fi AP/STA + Weather + Maps Push.<br>"
            "<b>Board #2 (Optional):</b> Flash <code>esp32_bt_audio_node/jetta_esp32_bt_node.ino</code> onto your 2nd ESP-WROOM-32. "
            "It joins <code>VW_JETTA_CAN</code> automatically and pairs with your phone as <b>VW Jetta 3DS BT</b>.<br><br>"
            "<b>Want 1-Board Only?</b> Change <code>#define ENABLE_SINGLE_BOARD_BT 1</code> at top of <code>jetta_esp32_bridge.ino</code>.</div>";
#endif
    html += "<p><a href='/' style='color:#6cf'>Back to Portal</a></p></body></html>";
    webServer.send(200, "text/html", html);
}

static void handleBtClearPost() {
#if ENABLE_SINGLE_BOARD_BT
    bt1ClearBonds();
#endif
    webServer.sendHeader("Location", "/bt");
    webServer.send(303, "text/plain", "");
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
                  "<h2>Unified Wireless SD Manager (v3.2_Bluetooth)</h2>"
                  "<p>Requires <b>SD Drop: ON (:8081)</b> on the 3DS. Path-jailed to <code>sdmc:/music</code> &amp; <code>v3_2_bluetooth</code> config/cameras.</p>"
                  "<div class='box'><h3>Upload cameras.csv / layout.cfg / profiles.cfg</h3>"
                  "<input type='file' id='cfgFile'><button onclick='uploadCfg()'>Upload to v3.2 Config</button></div>"
                  "<div class='box'><h3>SD Music Folder</h3><button onclick=\"loadDir('music')\">Refresh Music</button><div id='musicList'></div></div>"
                  "<div class='box'><h3>v3.2 Config &amp; Cameras</h3><button onclick=\"loadDir('cfg')\">Refresh Config</button><div id='cfgList'></div></div>"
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
    webServer.on("/bt", HTTP_GET, handleBtPage);
    webServer.on("/bt/clear", HTTP_POST, handleBtClearPost);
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
#if ENABLE_SINGLE_BOARD_BT
        bt1PollLoop();
#endif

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
        if (!isSingleBoardBtBusy()) {
            if (now - s_last_spotify_poll >= 2000) {
                s_last_spotify_poll = now;
                if (s_spotify_relay_enabled) pollSpotifyNowPlaying();
            }
            if (s_weather_relay_enabled && (s_last_weather_poll_ms == 0 || (now - s_last_weather_poll_ms) >= 900000UL)) {
                s_last_weather_poll_ms = now;
                pollLiveWeather();
            }
        }

        vTaskDelay(pdMS_TO_TICKS(ENABLE_SINGLE_BOARD_BT ? 2 : 10));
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
#if ENABLE_SINGLE_BOARD_BT
    bt1Begin();
#endif

    xTaskCreatePinnedToCore(mediaRelayTask, "mediaRelay", 12288, NULL, 1, NULL, 0);
    Serial.println("[INIT] v3.2_Bluetooth Dual-Mode CAN + GPS + Optional BT Bridge Ready.");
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
