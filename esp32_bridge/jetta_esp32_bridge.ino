/*
 * 2013 VW Jetta SE (2.5L 07K, Automatic) — ESP32 Deep CAN + GPS + Connected Media Bridge (Pro V3.0)
 *
 * Hardware:
 *   - ESP32 Development Board (ESP32-WROOM-32 / S3)
 *   - SN65HVD230 3.3V CAN Transceiver (OBD-II CAN High Pin 6, CAN Low Pin 14)
 *     - ESP32 GPIO 4  -> CAN TX (Transceiver CTX)
 *     - ESP32 GPIO 5  -> CAN RX (Transceiver CRX)
 *   - u-blox NEO-6M GPS Module (with ceramic antenna):
 *     - ESP32 GPIO 16 -> GPS TX (Serial2 RX)
 *     - ESP32 GPIO 17 -> GPS RX (Serial2 TX)
 *     - 3.3V & GND
 *   - 12V to 5V DC-DC Step-Down Buck Converter (from OBD-II Pin 16 12V to ESP32 VIN)
 *
 * Pro V3.0 Dual-Mode Zero-Network-Juggling Architecture:
 *   - WiFi.mode(WIFI_AP_STA):
 *       * SoftAP ("VW_JETTA_CAN" @ 192.168.4.1): Nintendo 3DS stays permanently connected here.
 *       * STA (Auto-Join Home Wi-Fi in driveway / Phone Hotspot while driving):
 *           - Exposes http://jetta3ds.local via mDNS on Home Wi-Fi (no network switching!).
 *           - Phone stays on mobile data + native VW Jetta factory Bluetooth while driving.
 *   - Core 1 (loop): 500 kbps TWAI CAN + NEO-6M GPS + 50Hz UDP :35555 telemetry broadcast.
 *   - Core 0 (mediaRelayTask):
 *       * Option 1 (OFF by default on 3DS): Web Portal (/music) with client-side Web Audio API
 *         conversion of user-owned DRM-free audio to 16-bit 44.1kHz stereo .wav, streaming
 *         directly to 3DS TCP :8081 (sdmc:/music/) without removing the SD card.
 *       * Option 2 (OFF by default): Official Spotify Web API (OAuth 2.0 PKCE) remote controller
 *         relaying Now Playing metadata on UDP :35556 and 3DS playback commands on UDP :35557.
 *         Audio playback stays natively inside the official Spotify app on the user's phone.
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

// SoftAP (3DS permanent network)
const char* AP_SSID = "VW_JETTA_CAN";
const char* AP_PASS = "volkswagen";
const char* MDNS_HOSTNAME = "jetta3ds";

// UDP / TCP Ports
const uint16_t UDP_TELEMETRY_PORT  = 35555;
const uint16_t UDP_MEDIA_META_PORT = 35556;
const uint16_t UDP_MEDIA_CMD_PORT  = 35557;
const uint16_t TCP_3DS_UPLOAD_PORT = 8081;

#define CAN_TX_PIN GPIO_NUM_4
#define CAN_RX_PIN GPIO_NUM_5
#define GPS_RX_PIN 16
#define GPS_TX_PIN 17

// Official Spotify Web API Endpoints (Remote Control & Now Playing only)
static const char* SPOTIFY_AUTH_URL   = "https://accounts.spotify.com/authorize";
static const char* SPOTIFY_TOKEN_URL  = "https://accounts.spotify.com/api/token";
static const char* SPOTIFY_API_BASE   = "https://api.spotify.com/v1/me/player";

// Media Command IDs (3DS -> ESP32 on UDP :35557)
enum MediaCmdId : uint8_t {
    MEDIA_CMD_HELLO      = 0, // Registers 3DS IP on SoftAP
    MEDIA_CMD_PLAY_PAUSE = 1,
    MEDIA_CMD_NEXT       = 2,
    MEDIA_CMD_PREV       = 3,
    MEDIA_CMD_VOL_UP     = 4,
    MEDIA_CMD_VOL_DOWN   = 5
};

// GPS NMEA Talker Mode (persisted in ESP32 NVS; AUTO detects once on first init and saves)
enum GpsTalkerMode : uint8_t {
    GPS_MODE_AUTO    = 0, // Probe on first init (GP vs GN vs BOTH), then save to NVS
    GPS_MODE_GP_ONLY = 1, // $GPRMC / $GPGGA (classic NEO-6M)
    GPS_MODE_GN_ONLY = 2, // $GNRMC / $GNGGA (ATGM336H-5N / NEO-M8N)
    GPS_MODE_BOTH    = 3  // Accept both $GP and $GN talkers
};

HardwareSerial gpsSerial(2); // Serial2 for NEO-6M GPS
WiFiUDP udpTelemetry;
WiFiUDP udpMedia;
WebServer webServer(80);
Preferences prefs;

#pragma pack(push, 1)
typedef struct {
    uint32_t magic;             // 0x56574342 ('VWCB' Pro V2/V3)
    uint16_t packet_seq;

    // Engine Core
    uint16_t rpm;               // RPM * 4
    uint8_t  speed_kmh;         // Speed in km/h
    int8_t   coolant_c;         // Coolant Temp in °C
    int8_t   intake_c;          // Intake Temp in °C
    uint8_t  throttle_pct;      // Throttle 0-100%
    uint8_t  engine_load_pct;   // Load 0-100%
    uint16_t map_kpa;           // MAP in kPa
    uint16_t maf_gps;           // MAF in (g/s * 100)
    int16_t  stft_pct;          // STFT (trim * 100)
    int16_t  ltft_pct;          // LTFT (trim * 100)
    int8_t   timing_deg;        // Ignition Timing
    uint8_t  fuel_level_pct;    // Fuel 0-100%
    uint16_t ecu_mv;            // Millivolts (e.g. 14200 = 14.2V)

    // Transmission (09G)
    uint8_t  current_gear;      // 0:P, 1:R, 2:N, 3:D, 4:S, 5-10: M1..M6
    uint8_t  target_gear;
    int8_t   atf_temp_c;        // Transmission Fluid Temp °C
    int16_t  tcc_slip_rpm;      // Slip RPM
    uint8_t  tcc_state;         // 0: Open, 1: Slip, 2: Locked

    // Chassis & Handling
    uint16_t wheel_speed_fl;    // Speed * 100 (km/h)
    uint16_t wheel_speed_fr;
    uint16_t wheel_speed_rl;
    uint16_t wheel_speed_rr;
    int16_t  steering_angle_deg;// Steering angle (-540 to +540)
    uint16_t brake_pressure_bar;// Brake line pressure (Bar * 10)
    int16_t  lat_g_milli;       // Lateral G * 1000
    int16_t  lon_g_milli;       // Longitudinal G * 1000
    int16_t  yaw_rate_deg_s;    // Yaw rate * 10

    // 2.5L 07K Deep Engine Telemetry
    uint8_t  cyl_knock[5];      // Cyl 1-5 knock retard (deg * 2)
    uint8_t  cyl_misfire[5];    // Cyl 1-5 misfires
    int16_t  engine_torque_nm;  // Crank torque (Nm)
    uint16_t lambda_afr_milli;  // AFR * 100 (e.g. 1470 = 14.70:1)
    int8_t   vvt_cam_angle;     // Intake Cam Advance (deg)
    int8_t   oil_temp_c;        // Oil Temp °C

    // Body, Lighting & HVAC
    uint8_t  doors_mask;        // Bit 0: Driver, 1: Pass, 2: RL, 3: RR, 4: Trunk, 5: Hood
    uint8_t  lights_mask;       // Bit 0: Low, 1: High, 2: Left, 3: Right, 4: Brake
    uint8_t  fuel_liters;       // Liters in tank
    uint8_t  ac_pressure_bar;   // A/C Line Pressure (Bar)
    uint8_t  ac_torque_nm;      // A/C Compressor Absorbed Torque (Nm)
    int8_t   evap_temp_c;       // Evaporator Temp °C

    // Satellite GPS Navigation Data (From ESP32 NEO-6M Module)
    int32_t  gps_lat_e7;        // Latitude * 10,000,000
    int32_t  gps_lon_e7;        // Longitude * 10,000,000
    uint16_t gps_heading_deg;   // Heading in 0.1 deg (0 - 3600)
    uint16_t gps_speed_cms;     // Speed in cm/s
    int16_t  gps_alt_m;         // Altitude in meters
    uint8_t  gps_satellites;    // Satellite count
    uint8_t  gps_fix;           // 0: No Fix, 1: 2D/3D Lock

    uint8_t  dtc_count;
    uint8_t  flags;             // bit 0: CEL active, bit 1: ESP active
    uint16_t checksum;
} esp32_telemetry_packet_t;

// Pro V3.0 Media Metadata Packet (ESP32 -> 3DS on UDP :35556, 208 bytes)
typedef struct {
    uint32_t magic;             // 0x56574D44 ('VWMD')
    uint8_t  flags;             // bit 0: STA connected, bit 1: Spotify active, bit 2: Playing
    uint8_t  volume_pct;        // 0..100
    uint16_t seq;
    uint32_t progress_ms;
    uint32_t duration_ms;
    char     title[64];
    char     artist[64];
    char     album[62];
    uint16_t checksum;
} esp32_media_packet_t;

// Pro V3.0 Media Control Packet (3DS -> ESP32 on UDP :35557, 8 bytes)
typedef struct {
    uint32_t magic;             // 0x56574D43 ('VWMC')
    uint8_t  cmd;               // MediaCmdId
    uint8_t  param;             // Optional volume delta / param
    uint16_t checksum;
} esp32_media_cmd_t;
#pragma pack(pop)

// Global Telemetry State (Core 1)
static esp32_telemetry_packet_t g_packet;
static uint16_t s_seq = 0;
static uint32_t s_last_broadcast = 0;

// GPS Talker Auto-Detect & NVS Cache (Core 1 reads/detects; Core 0 flushes NVS)
static uint8_t       s_gps_config_mode      = GPS_MODE_AUTO; // User preference saved in NVS ("gps_cfg")
static uint8_t       s_gps_effective_mode   = GPS_MODE_AUTO; // Active fast-path mode (1=GP, 2=GN, 3=BOTH; 0=probing)
static uint8_t       s_gps_detected_mode    = 0;             // Saved first-init result in NVS ("gps_det")
static bool          s_gps_probe_saw_gp     = false;
static bool          s_gps_probe_saw_gn     = false;
static uint32_t      s_gps_probe_start_ms   = 0;
static volatile bool s_gps_nvs_save_pending = false;

// Global Connected Media Bridge State (Core 0)
static String s_home_ssid = "";
static String s_home_pass = "";
static String s_hot_ssid  = "";
static String s_hot_pass  = "";
static String s_3ds_ip_str = "192.168.4.2";
static bool   s_mdns_started = false;
static bool   s_sta_try_hotspot = false;
static uint32_t s_last_sta_attempt_ms = 0;

// Spotify OAuth 2.0 PKCE State (STRICT DEFAULT: OFF until user configures & enables)
static bool   s_spotify_relay_enabled = false;
static String s_spotify_client_id     = "";
static String s_spotify_refresh_token = "";
static String s_spotify_access_token  = "";
static String s_pkce_verifier         = "";
static uint32_t s_token_expiry_ms     = 0;
static uint32_t s_last_spotify_poll   = 0;
static uint16_t s_media_seq           = 0;
static esp32_media_packet_t g_media_pkt;

// Streaming Upload Proxy State (ESP32 -> 3DS TCP :8081)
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
    s_gps_config_mode       = prefs.getUChar("gps_cfg", GPS_MODE_AUTO);
    s_gps_detected_mode     = prefs.getUChar("gps_det", 0);
    prefs.end();

    if (s_gps_config_mode > GPS_MODE_BOTH) s_gps_config_mode = GPS_MODE_AUTO;
    if (s_gps_detected_mode > GPS_MODE_BOTH) s_gps_detected_mode = 0;
    s_gps_effective_mode = (s_gps_config_mode == GPS_MODE_AUTO) ? s_gps_detected_mode : s_gps_config_mode;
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

static void saveGpsPreferences() {
    prefs.begin("jetta3ds", false);
    prefs.putUChar("gps_cfg", s_gps_config_mode);
    prefs.putUChar("gps_det", s_gps_detected_mode);
    prefs.end();
}

static const char* gpsModeName(uint8_t mode) {
    switch (mode) {
        case GPS_MODE_GP_ONLY: return "GP ($GPRMC/$GPGGA)";
        case GPS_MODE_GN_ONLY: return "GN ($GNRMC/$GNGGA)";
        case GPS_MODE_BOTH:    return "BOTH ($GP + $GN)";
        default:               return "AUTO (Probing)";
    }
}

// =========================================================================
// CAN & GPS SUBSYSTEM (Core 1 — 50 Hz Real-Time Telemetry)
// =========================================================================

void setupCAN() {
    twai_general_config_t g_config = TWAI_GENERAL_CONFIG_DEFAULT(CAN_TX_PIN, CAN_RX_PIN, TWAI_MODE_NORMAL);
    twai_timing_config_t t_config = TWAI_TIMING_CONFIG_500KBITS(); // 500 kbps for VW PQ35
    twai_filter_config_t f_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();

    if (twai_driver_install(&g_config, &t_config, &f_config) == ESP_OK) {
        twai_start();
        Serial.println("[CAN] TWAI driver active at 500 kbps.");
    }
}

void parseNMEALine(char* line) {
    if (!line || line[0] != '$' || strlen(line) < 6) return;

    bool is_rmc = false;
    bool is_gga = false;
    uint8_t mode = s_gps_effective_mode;

    if (mode == GPS_MODE_GP_ONLY) {
        is_rmc = (strncmp(line, "$GPRMC", 6) == 0);
        is_gga = (!is_rmc && strncmp(line, "$GPGGA", 6) == 0);
    } else if (mode == GPS_MODE_GN_ONLY) {
        is_rmc = (strncmp(line, "$GNRMC", 6) == 0);
        is_gga = (!is_rmc && strncmp(line, "$GNGGA", 6) == 0);
    } else if (mode == GPS_MODE_BOTH) {
        if (line[1] == 'G' && (line[2] == 'P' || line[2] == 'N')) {
            is_rmc = (strncmp(line + 3, "RMC", 3) == 0);
            is_gga = (!is_rmc && strncmp(line + 3, "GGA", 3) == 0);
        }
    } else {
        // First-init probe (runs once until NVS gps_det is locked in)
        bool is_gp = (line[1] == 'G' && line[2] == 'P');
        bool is_gn = (line[1] == 'G' && line[2] == 'N');
        if (is_gp || is_gn) {
            is_rmc = (strncmp(line + 3, "RMC", 3) == 0);
            is_gga = (!is_rmc && strncmp(line + 3, "GGA", 3) == 0);
            if (is_rmc || is_gga) {
                uint32_t now = millis();
                if (s_gps_probe_start_ms == 0) {
                    s_gps_probe_start_ms = (now != 0) ? now : 1;
                }
                if (is_gp) s_gps_probe_saw_gp = true;
                if (is_gn) s_gps_probe_saw_gn = true;

                if ((now - s_gps_probe_start_ms) >= 4000) {
                    uint8_t det = (s_gps_probe_saw_gp && s_gps_probe_saw_gn) ? GPS_MODE_BOTH :
                                  (s_gps_probe_saw_gn ? GPS_MODE_GN_ONLY : GPS_MODE_GP_ONLY);
                    s_gps_detected_mode = det;
                    s_gps_effective_mode = det;
                    s_gps_nvs_save_pending = true;
                    Serial.printf("[GPS] First-init auto-detected talker: %s (saved to NVS)\n", gpsModeName(det));
                }
            }
        }
    }

    if (is_rmc) {
        char* token;
        int field = 0;
        char* p = line;
        bool valid = false;

        while ((token = strsep(&p, ",")) != NULL) {
            if (field == 2) {
                valid = (token[0] == 'A');
                g_packet.gps_fix = valid ? 1 : 0;
            } else if (field == 3 && valid && strlen(token) >= 4) {
                float raw_lat = atof(token);
                int deg = (int)(raw_lat / 100);
                float min = raw_lat - (deg * 100);
                float dec_lat = deg + (min / 60.0f);
                g_packet.gps_lat_e7 = (int32_t)(dec_lat * 10000000.0f);
            } else if (field == 4 && valid) {
                if (token[0] == 'S') g_packet.gps_lat_e7 = -g_packet.gps_lat_e7;
            } else if (field == 5 && valid && strlen(token) >= 5) {
                float raw_lon = atof(token);
                int deg = (int)(raw_lon / 100);
                float min = raw_lon - (deg * 100);
                float dec_lon = deg + (min / 60.0f);
                g_packet.gps_lon_e7 = (int32_t)(dec_lon * 10000000.0f);
            } else if (field == 6 && valid) {
                if (token[0] == 'W') g_packet.gps_lon_e7 = -g_packet.gps_lon_e7;
            } else if (field == 7 && valid) {
                float knots = atof(token);
                g_packet.gps_speed_cms = (uint16_t)(knots * 51.4444f);
            } else if (field == 8 && valid) {
                float course = atof(token);
                g_packet.gps_heading_deg = (uint16_t)(course * 10.0f);
            }
            field++;
        }
    } else if (is_gga) {
        char* token;
        int field = 0;
        char* p = line;

        while ((token = strsep(&p, ",")) != NULL) {
            if (field == 7) {
                g_packet.gps_satellites = (uint8_t)atoi(token);
            } else if (field == 9) {
                g_packet.gps_alt_m = (int16_t)atof(token);
            }
            field++;
        }
    }
}

void processCANMessage(const twai_message_t& msg) {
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
// OPTION 2: OFFICIAL SPOTIFY WEB API RELAY (Core 0 — OAuth 2.0 PKCE)
// =========================================================================

static bool refreshSpotifyAccessToken() {
    if (s_spotify_client_id.length() == 0 || s_spotify_refresh_token.length() == 0) return false;
    if (WiFi.status() != WL_CONNECTED) return false;

    WiFiClientSecure client;
    client.setInsecure(); // Note: For production pinning, load DigiCert Global Root G2 CA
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
        bool currentlyPlaying = ((g_media_pkt.flags & 0x04) != 0);
        url += currentlyPlaying ? "/pause" : "/play";
        isPut = true;
    } else if (cmd == MEDIA_CMD_NEXT) {
        url += "/next";
    } else if (cmd == MEDIA_CMD_PREV) {
        url += "/previous";
    } else if (cmd == MEDIA_CMD_VOL_UP || cmd == MEDIA_CMD_VOL_DOWN) {
        int vol = (int)g_media_pkt.volume_pct + ((cmd == MEDIA_CMD_VOL_UP) ? (int)param : -(int)param);
        if (vol < 0) vol = 0;
        if (vol > 100) vol = 100;
        g_media_pkt.volume_pct = (uint8_t)vol;
        url += "/volume?volume_percent=" + String(vol);
        isPut = true;
    } else {
        return;
    }

    if (http.begin(client, url)) {
        http.addHeader("Authorization", "Bearer " + s_spotify_access_token);
        http.addHeader("Content-Length", "0");
        if (isPut) http.PUT("");
        else http.POST("");
        http.end();
    }
    s_last_spotify_poll = 0; // Immediately refresh HUD metadata
}

static void pollSpotifyNowPlaying() {
    bool staOk = (WiFi.status() == WL_CONNECTED);
    g_media_pkt.magic = 0x56574D44; // 'VWMD'
    g_media_pkt.flags = staOk ? 0x01 : 0x00;

    if (staOk && s_spotify_relay_enabled && ensureSpotifyToken()) {
        WiFiClientSecure client;
        client.setInsecure();
        HTTPClient http;
        if (http.begin(client, String(SPOTIFY_API_BASE) + "/currently-playing")) {
            http.addHeader("Authorization", "Bearer " + s_spotify_access_token);
            int code = http.GET();
            if (code == 200) {
                String json = http.getString();
                bool isPlaying = extractJsonBool(json, "is_playing", false);
                int32_t prog = extractJsonInt(json, "progress_ms", 0);
                int32_t dur  = extractJsonInt(json, "duration_ms", 0);
                int itemPos  = json.indexOf("\"item\"");
                int artPos   = json.indexOf("\"artists\"", itemPos > 0 ? itemPos : 0);
                int albPos   = json.indexOf("\"album\"", itemPos > 0 ? itemPos : 0);

                String artist = (artPos >= 0) ? extractJsonString(json, "name", artPos) : "";
                String album  = (albPos >= 0) ? extractJsonString(json, "name", albPos) : "";
                int titleSearchPos = (itemPos >= 0) ? itemPos : 0;
                // Track name appears after "item" -> skip album/artist names by finding "popularity" or last "name"
                int trackKeyPos = json.indexOf("\"track_number\"", titleSearchPos);
                String title = "";
                if (trackKeyPos > titleSearchPos) {
                    int nameIdx = json.lastIndexOf("\"name\":\"", trackKeyPos);
                    if (nameIdx >= 0) title = extractJsonString(json, "name", nameIdx);
                }
                if (title.length() == 0 && itemPos >= 0) {
                    title = extractJsonString(json, "name", itemPos);
                }

                g_media_pkt.flags |= 0x02; // Spotify active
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

// =========================================================================
// WEB PORTAL ROUTES (Home Wi-Fi mDNS http://jetta3ds.local & AP 192.168.4.1)
// =========================================================================

static void handleRootPage() {
    String staState = (WiFi.status() == WL_CONNECTED)
        ? ("CONNECTED to " + WiFi.SSID() + " (" + WiFi.localIP().toString() + ")")
        : "OFFLINE (AP Only)";
    String gpsState = String(gpsModeName(s_gps_config_mode)) + " [Active: " + String(gpsModeName(s_gps_effective_mode)) + "]";
    String html = "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
                  "<title>VW Jetta 3DS Pro V3.0 Bridge</title>"
                  "<style>body{font-family:sans-serif;background:#0d1320;color:#eef;padding:18px;max-width:640px;margin:auto}"
                  "a.btn{display:block;padding:14px;margin:10px 0;background:#1a65c0;color:#fff;text-decoration:none;border-radius:8px;font-weight:bold}"
                  ".card{background:#162033;padding:14px;border-radius:8px;margin-bottom:14px}</style></head><body>"
                  "<h2>VW Jetta 3DS Pro V3.0 Dual-Mode Bridge</h2>"
                  "<div class='card'><b>SoftAP (3DS):</b> VW_JETTA_CAN (192.168.4.1)<br>"
                  "<b>Detected 3DS IP:</b> " + s_3ds_ip_str + "<br>"
                  "<b>Upstream STA:</b> " + staState + "<br>"
                  "<b>GPS NMEA Mode:</b> " + gpsState + "<br>"
                  "<b>Spotify Relay:</b> " + String(s_spotify_relay_enabled ? "ENABLED" : "OFF (Default)") + "</div>"
                  "<a class='btn' href='/music'>1. Wireless DRM-Free Music Uploader (to 3DS SD)</a>"
                  "<a class='btn' href='/spotify'>2. Official Spotify Remote Setup (OAuth PKCE)</a>"
                  "<a class='btn' href='/wifi'>3. Wi-Fi Auto-Join &amp; GPS Talker Settings</a>"
                  "</body></html>";
    webServer.send(200, "text/html", html);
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

        if (webServer.hasArg("gps_mode")) {
            int gm = webServer.arg("gps_mode").toInt();
            if (gm >= GPS_MODE_AUTO && gm <= GPS_MODE_BOTH) {
                s_gps_config_mode = (uint8_t)gm;
                if (s_gps_config_mode == GPS_MODE_AUTO) {
                    s_gps_detected_mode = 0;
                    s_gps_probe_saw_gp = false;
                    s_gps_probe_saw_gn = false;
                    s_gps_probe_start_ms = 0;
                    s_gps_effective_mode = GPS_MODE_AUTO;
                } else {
                    s_gps_effective_mode = s_gps_config_mode;
                }
                s_gps_nvs_save_pending = false;
                saveGpsPreferences();
            }
        }
        s_last_sta_attempt_ms = 0; // Trigger immediate reconnect attempt
    }

    String optAuto = String(s_gps_config_mode == GPS_MODE_AUTO ? " selected" : "");
    String optGp   = String(s_gps_config_mode == GPS_MODE_GP_ONLY ? " selected" : "");
    String optGn   = String(s_gps_config_mode == GPS_MODE_GN_ONLY ? " selected" : "");
    String optBoth = String(s_gps_config_mode == GPS_MODE_BOTH ? " selected" : "");

    String html = "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
                  "<title>Wi-Fi & GPS Bridge Setup</title>"
                  "<style>body{font-family:sans-serif;background:#0d1320;color:#eef;padding:18px;max-width:600px;margin:auto}"
                  "input,select{width:100%;padding:10px;margin:6px 0 14px;box-sizing:border-box;border-radius:6px;border:1px solid #355;background:#162033;color:#eef}"
                  "button{padding:12px 20px;background:#0a9955;color:#fff;border:0;border-radius:6px;font-weight:bold}</style></head><body>"
                  "<h2>Zero-Switch Wi-Fi &amp; GPS Setup</h2>"
                  "<p>Save your Home Wi-Fi (for driveway uploads via <b>http://jetta3ds.local</b>) and Phone Hotspot "
                  "(for driving Spotify Remote while keeping Jetta Bluetooth + Mobile Data active).</p>"
                  "<form method='POST' action='/wifi'>"
                  "<label>Slot A — Home Wi-Fi SSID:</label><input name='home_ssid' value='" + s_home_ssid + "'>"
                  "<label>Slot A — Home Wi-Fi Password:</label><input type='password' name='home_pass' value='" + s_home_pass + "'>"
                  "<label>Slot B — Phone Hotspot SSID:</label><input name='hot_ssid' value='" + s_hot_ssid + "'>"
                  "<label>Slot B — Phone Hotspot Password:</label><input type='password' name='hot_pass' value='" + s_hot_pass + "'>"
                  "<label>3DS SoftAP IP (auto-detected):</label><input name='ip_3ds' value='" + s_3ds_ip_str + "'>"
                  "<label>GPS NMEA Talker Mode (Saved in NVS — Active: " + String(gpsModeName(s_gps_effective_mode)) + "):</label>"
                  "<select name='gps_mode'>"
                  "<option value='0'" + optAuto + ">Auto-Detect on First Init &amp; Save to NVS</option>"
                  "<option value='1'" + optGp   + ">GP Only ($GPRMC/$GPGGA — NEO-6M)</option>"
                  "<option value='2'" + optGn   + ">GN Only ($GNRMC/$GNGGA — ATGM336H / NEO-M8N)</option>"
                  "<option value='3'" + optBoth + ">Both ($GP + $GN Talkers)</option>"
                  "</select>"
                  "<button type='submit'>Save &amp; Connect</button></form>"
                  "<p><a href='/' style='color:#6cf'>Back to Portal</a></p></body></html>";
    webServer.send(200, "text/html", html);
}

// Option 1: Browser DRM-Free Music Uploader (Web Audio API 44.1kHz 16-bit Stereo WAV Auto-Conversion)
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
<p>Drop your own DRM-free audio files (.mp3, .wav, .ogg, .flac). Make sure <b>SD Upload Receiver (:8081)</b> is toggled <b>ON</b> in the 3DS Jukebox tab first.</p>
<div class="drop">
  <input type="file" id="files" accept="audio/*" multiple><br><br>
  <label><input type="checkbox" id="autoWav" checked> Auto-convert to 44.1kHz 16-bit Stereo WAV (recommended for &lt;1% 3DS CPU)</label><br><br>
  <button onclick="uploadAll()">Convert &amp; Send to 3DS SD</button>
</div>
<div id="log">Ready.</div>
<p><a href="/" style="color:#6cf">Back to Portal</a></p>
<script>
const logEl = document.getElementById('log');
function log(m){ logEl.textContent += '\n' + m; }
function encodeWav16Stereo44k(audioBuf){
  const sr = 44100;
  const numCh = 2;
  const srcLen = audioBuf.length;
  const ch0 = audioBuf.getChannelData(0);
  const ch1 = audioBuf.numberOfChannels > 1 ? audioBuf.getChannelData(1) : ch0;
  const ratio = audioBuf.sampleRate / sr;
  const outLen = Math.floor(srcLen / ratio);
  const buf = new ArrayBuffer(44 + outLen * numCh * 2);
  const v = new DataView(buf);
  const ws = (o, s) => { for(let i=0;i<s.length;i++) v.setUint8(o+i, s.charCodeAt(i)); };
  ws(0,'RIFF'); v.setUint32(4, 36 + outLen * 4, true); ws(8,'WAVE');
  ws(12,'fmt '); v.setUint32(16, 16, true); v.setUint16(20, 1, true);
  v.setUint16(22, numCh, true); v.setUint32(24, sr, true); v.setUint32(28, sr * 4, true);
  v.setUint16(32, 4, true); v.setUint16(34, 16, true);
  ws(36,'data'); v.setUint32(40, outLen * 4, true);
  let off = 44;
  for(let i=0;i<outLen;i++){
    const idx = Math.min(srcLen - 1, Math.floor(i * ratio));
    let l = Math.max(-1, Math.min(1, ch0[idx]));
    let r = Math.max(-1, Math.min(1, ch1[idx]));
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
      let blob = f;
      let outName = f.name;
      if(convert){
        log('Decoding ' + f.name + ' via Web Audio API...');
        const arr = await f.arrayBuffer();
        const decoded = await ctx.decodeAudioData(arr);
        blob = encodeWav16Stereo44k(decoded);
        outName = f.name.replace(/\.[^.]+$/, '') + '.wav';
      }
      log('Streaming ' + outName + ' (' + Math.round(blob.size/1024) + ' KB) to 3DS...');
      const fd = new FormData();
      fd.append('file', blob, outName);
      const res = await fetch('/api/upload?name=' + encodeURIComponent(outName), {method:'POST', body:fd});
      log(res.ok ? ('DONE: ' + outName) : ('ERROR: ' + await res.text()));
    } catch(e){ log('FAILED: ' + e.message); }
  }
}
</script></body></html>
)HTML";

static void handleMusicPage() {
    webServer.send_P(200, "text/html", MUSIC_UPLOAD_HTML);
}

static void handleMusicUploadData() {
    HTTPUpload& upload = webServer.upload();
    if (upload.status == UPLOAD_FILE_START) {
        String fname = webServer.hasArg("name") ? webServer.arg("name") : upload.filename;
        fname = sanitizeFilename(fname);
        s_upload_active = false;
        s_upload_ok = false;
        s_upload_bytes = 0;
        s_upload_error = "";

        IPAddress targetIp;
        if (!targetIp.fromString(s_3ds_ip_str)) targetIp = IPAddress(192, 168, 4, 2);

        if (s_upload_client.connect(targetIp, TCP_3DS_UPLOAD_PORT, 3000)) {
            String req = "POST /upload?name=" + fname + " HTTP/1.1\r\n"
                         "Host: " + s_3ds_ip_str + "\r\n"
                         "Connection: close\r\n\r\n";
            s_upload_client.print(req);
            s_upload_active = true;
        } else {
            s_upload_error = "Could not connect to 3DS :8081 (is Wireless SD Receiver toggled ON on the 3DS?)";
        }
    } else if (upload.status == UPLOAD_FILE_WRITE) {
        if (s_upload_active && s_upload_client.connected()) {
            size_t written = s_upload_client.write(upload.buf, upload.currentSize);
            s_upload_bytes += written;
            if (written != upload.currentSize) {
                s_upload_error = "Stream interrupted to 3DS";
                s_upload_active = false;
                s_upload_client.stop();
            }
        }
    } else if (upload.status == UPLOAD_FILE_END) {
        if (s_upload_active) {
            s_upload_client.flush();
            s_upload_client.stop();
            s_upload_active = false;
            s_upload_ok = true;
        }
    } else if (upload.status == UPLOAD_FILE_ABORTED) {
        if (s_upload_active) {
            s_upload_client.stop();
            s_upload_active = false;
        }
        s_upload_error = "Upload aborted";
    }
}

static void handleMusicUploadDone() {
    if (s_upload_ok) {
        webServer.send(200, "text/plain", "Uploaded " + String(s_upload_bytes) + " bytes to 3DS sdmc:/music/");
    } else {
        webServer.send(502, "text/plain", s_upload_error.length() ? s_upload_error : "Upload failed");
    }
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
                  "<p>Controls Spotify playback natively on your phone (keeps factory VW Jetta Bluetooth &amp; mobile data). "
                  "Add <code>" + redirectUri + "</code> as Redirect URI in your Spotify Developer Dashboard.</p>"
                  "<form method='POST' action='/spotify'>"
                  "<label>Spotify Client ID:</label><input type='text' name='client_id' value='" + s_spotify_client_id + "'>"
                  "<label><input type='checkbox' name='sp_en' value='1' " + String(s_spotify_relay_enabled ? "checked" : "") + "> Enable ESP32 Spotify Relay (OFF by default)</label><br><br>"
                  "<button type='submit'>Save Settings</button></form>";
    if (authLink.length() > 0) {
        html += "<p><a class='btn' href='" + authLink + "'>Authorize with Official Spotify OAuth</a></p>";
    }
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
        int status = http.POST(body);
        if (status == 200) {
            String payload = http.getString();
            s_spotify_access_token  = extractJsonString(payload, "access_token");
            s_spotify_refresh_token = extractJsonString(payload, "refresh_token");
            int32_t expiresIn = extractJsonInt(payload, "expires_in", 3600);
            s_token_expiry_ms = millis() + (uint32_t)((expiresIn > 120 ? expiresIn - 120 : 60) * 1000UL);
            s_spotify_relay_enabled = true;
            saveSpotifyPreferences();
            http.end();
            webServer.send(200, "text/html", "<h3>Spotify Remote Paired!</h3><p>Enable Spotify Remote on the 3DS Jukebox tab to display live Now Playing.</p><a href='/'>Back</a>");
            return;
        }
        http.end();
    }
    webServer.send(500, "text/plain", "Spotify token exchange failed. Check internet & Redirect URI.");
}

// =========================================================================
// CORE 0 FREERTOS TASK (Dual-Mode STA Auto-Join + Portal + Spotify Relay)
// =========================================================================

static void manageUpstreamSta() {
    if (WiFi.status() == WL_CONNECTED) {
        if (!s_mdns_started) {
            if (MDNS.begin(MDNS_HOSTNAME)) {
                MDNS.addService("http", "tcp", 80);
                s_mdns_started = true;
                Serial.println("[mDNS] http://jetta3ds.local active.");
            }
        }
        return;
    }

    s_mdns_started = false;
    uint32_t now = millis();
    if (now - s_last_sta_attempt_ms < 12000) return;
    s_last_sta_attempt_ms = now;

    // Alternate between Slot A (Home Wi-Fi) and Slot B (Phone Hotspot)
    String targetSsid = "";
    String targetPass = "";
    if (!s_sta_try_hotspot && s_home_ssid.length() > 0) {
        targetSsid = s_home_ssid;
        targetPass = s_home_pass;
    } else if (s_hot_ssid.length() > 0) {
        targetSsid = s_hot_ssid;
        targetPass = s_hot_pass;
    } else if (s_home_ssid.length() > 0) {
        targetSsid = s_home_ssid;
        targetPass = s_home_pass;
    }
    s_sta_try_hotspot = !s_sta_try_hotspot;

    if (targetSsid.length() > 0) {
        Serial.printf("[STA] Auto-joining upstream '%s'...\n", targetSsid.c_str());
        WiFi.begin(targetSsid.c_str(), targetPass.c_str());
    }
}

static void mediaRelayTask(void* param) {
    (void)param;
    udpMedia.begin(UDP_MEDIA_CMD_PORT);

    webServer.on("/", HTTP_GET, handleRootPage);
    webServer.on("/wifi", HTTP_GET, handleWifiPage);
    webServer.on("/wifi", HTTP_POST, handleWifiPage);
    webServer.on("/music", HTTP_GET, handleMusicPage);
    webServer.on("/api/upload", HTTP_POST, handleMusicUploadDone, handleMusicUploadData);
    webServer.on("/spotify", HTTP_GET, handleSpotifyPage);
    webServer.on("/spotify", HTTP_POST, handleSpotifyPage);
    webServer.on("/callback", HTTP_GET, handleSpotifyCallback);
    webServer.begin();

    for (;;) {
        webServer.handleClient();
        manageUpstreamSta();

        if (s_gps_nvs_save_pending) {
            s_gps_nvs_save_pending = false;
            saveGpsPreferences();
        }

        // Check incoming 3DS UDP media commands (Port 35557)
        int pktLen = udpMedia.parsePacket();
        if (pktLen == (int)sizeof(esp32_media_cmd_t)) {
            esp32_media_cmd_t cmdPkt;
            if (udpMedia.read((uint8_t*)&cmdPkt, sizeof(cmdPkt)) == (int)sizeof(cmdPkt)) {
                uint16_t expected = computeChecksum((const uint8_t*)&cmdPkt, sizeof(cmdPkt) - 2);
                if (cmdPkt.magic == 0x56574D43 && cmdPkt.checksum == expected) {
                    // Auto-learn 3DS SoftAP IP address for TCP :8081 music uploads
                    IPAddress srcIp = udpMedia.remoteIP();
                    if (srcIp[0] == 192 && srcIp[1] == 168 && srcIp[2] == 4) {
                        s_3ds_ip_str = srcIp.toString();
                    }
                    if (cmdPkt.cmd != MEDIA_CMD_HELLO) {
                        dispatchSpotifyCommand(cmdPkt.cmd, cmdPkt.param);
                    }
                }
            }
        }

        // Poll Spotify metadata every 2 seconds when relay enabled
        uint32_t now = millis();
        if (now - s_last_spotify_poll >= 2000) {
            s_last_spotify_poll = now;
            if (s_spotify_relay_enabled) {
                pollSpotifyNowPlaying();
            }
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void setup() {
    Serial.begin(115200);
    gpsSerial.begin(9600, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);

    memset(&g_packet, 0, sizeof(g_packet));
    g_packet.magic = 0x56574342; // 'VWCB'
    g_packet.ecu_mv = 14200;
    g_packet.lambda_afr_milli = 1470;
    g_packet.gps_lat_e7 = 302672000;
    g_packet.gps_lon_e7 = -977431000;
    g_packet.gps_heading_deg = 900;

    memset(&g_media_pkt, 0, sizeof(g_media_pkt));
    g_media_pkt.magic = 0x56574D44; // 'VWMD'
    g_media_pkt.volume_pct = 80;

    loadPreferences();

    // Dual-Mode AP+STA: 3DS stays permanently on VW_JETTA_CAN while ESP32 auto-joins Home/Hotspot
    WiFi.mode(WIFI_AP_STA);
    WiFi.setAutoReconnect(true);
    WiFi.softAP(AP_SSID, AP_PASS, 1, 0, 4);
    udpTelemetry.begin(UDP_TELEMETRY_PORT);
    setupCAN();

    // Run HTTP portal, mDNS, upload proxy & official Spotify Web API relay on Core 0
    xTaskCreatePinnedToCore(mediaRelayTask, "mediaRelay", 10240, NULL, 1, NULL, 0);
    Serial.println("[INIT] Pro V3.0 Dual-Mode CAN + GPS + Connected Media Bridge Ready.");
}

void loop() {
    // 1. Process GPS Serial Stream from NEO-6M
    static char gps_buf[128];
    static int gps_idx = 0;
    while (gpsSerial.available()) {
        char c = gpsSerial.read();
        if (c == '\n' || c == '\r') {
            if (gps_idx > 0) {
                gps_buf[gps_idx] = '\0';
                parseNMEALine(gps_buf);
                gps_idx = 0;
            }
        } else if (gps_idx < (int)sizeof(gps_buf) - 1) {
            gps_buf[gps_idx++] = c;
        }
    }

    // 2. Process Jetta CAN Bus Messages
    twai_message_t rx_msg;
    while (twai_receive(&rx_msg, 0) == ESP_OK) {
        processCANMessage(rx_msg);
    }

    // 3. 50Hz UDP Telemetry Broadcast to 3DS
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
