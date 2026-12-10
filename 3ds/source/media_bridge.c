#include "media_bridge.h"
#include "audio_player.h"
#include "layout_manager.h"
#include "dtc_scanner.h"
#include "env_grade_advisor.h"
#include "safety_monitor.h"
#include "led_alerts.h"
#include "drive_profiles.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dirent.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define V31_CFG_DIR "sdmc:/3ds/jetta_telemetry_v3_2_bluetooth"

#pragma pack(push, 1)
typedef struct {
    uint32_t magic;             // 0x56574D44 ('VWMD')
    uint8_t  flags;             // bit 0: STA ok, bit 1: Spotify active, bit 2: Playing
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

// Pro V3.1 DTC Packet (ESP32 -> 3DS on UDP :35558)
typedef struct {
    uint32_t magic;             // 0x56574454 ('VWDT')
    uint8_t  count;
    uint8_t  reserved;
    uint16_t codes[12];
    uint16_t checksum;
} esp32_dtc_packet_t;

// Pro V3.1 Live Weather Packet (ESP32 -> 3DS on UDP :35558)
typedef struct {
    uint32_t magic;             // 0x56575758 ('VWWX')
    int16_t  temp_c_x10;        // Temp C * 10
    uint16_t precip_mm_x10;     // Precip mm * 10
    uint16_t wind_kmh_x10;      // Wind km/h * 10
    uint8_t  wmo_code;
    uint8_t  valid;
    uint16_t checksum;
} esp32_weather_packet_t;

// Last Parked Pin Packet (3DS -> ESP32 on UDP :35557)
typedef struct {
    uint32_t magic;             // 0x5657504B ('VWPK')
    int32_t  lat_e7;
    int32_t  lon_e7;
    uint16_t checksum;
} esp32_parked_pin_t;

// V3.15 On-Request Google Maps Phone Push Packet (3DS -> ESP32 on UDP :35557)
typedef struct {
    uint32_t magic;             // 0x56574750 ('VWGP')
    int32_t  lat_e7;
    int32_t  lon_e7;
    uint8_t  trip_cat;
    uint8_t  push_phone;
    uint16_t checksum;
} esp32_maps_pin_req_t;
#pragma pack(pop)

media_bridge_state_t g_media_bridge;

static LightLock s_media_lock;
static int       s_udp_meta_fd = -1;
static int       s_udp_aux_fd  = -1;
static int       s_tcp_listen_fd = -1;
static int       s_tcp_client_fd = -1;
static FILE*     s_upload_file = NULL;
static bool      s_upload_is_cfg = false;
static bool      s_header_parsed = false;
static char      s_header_buf[1024];
static int       s_header_len = 0;
static u64       s_last_hello_ms = 0;

static const char* s_source_names[MEDIA_SOURCE_COUNT] = {
    "AUTO",
    "SPOTIFY",
    "SD LOCAL",
    "BT PHONE"
};

static uint16_t media_checksum(const uint8_t* ptr, size_t len) {
    uint16_t sum = 0;
    for (size_t i = 0; i < len; i++) sum += ptr[i];
    return sum;
}

static void url_decode_str(char* s) {
    char* src = s;
    char* dst = s;
    while (*src) {
        if (*src == '%' && src[1] && src[2]) {
            char hex[3] = { src[1], src[2], '\0' };
            *dst++ = (char)strtol(hex, NULL, 16);
            src += 3;
        } else if (*src == '+') {
            *dst++ = ' ';
            src++;
        } else {
            *dst++ = *src++;
        }
    }
    *dst = '\0';
}

// Strict path-jail sanitizer: blocks '/', '\', '..', and restricts extensions
static bool sanitize_jailed_filename(const char* raw, bool is_cfg_dir, char* out, size_t out_sz) {
    if (!out || out_sz < 16) return false;
    char tmp[128];
    strncpy(tmp, raw ? raw : "", sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';
    url_decode_str(tmp);

    const char* base = tmp;
    for (const char* p = tmp; *p; p++) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }

    size_t w = 0;
    for (const char* p = base; *p && w < out_sz - 6; p++) {
        unsigned char c = (unsigned char)*p;
        if (isalnum(c) || c == '_' || c == '-' || c == '.' || c == ' ') {
            if (c == '.' && w > 0 && out[w - 1] == '.') continue; // Block ".."
            out[w++] = (char)c;
        }
    }
    while (w > 0 && (out[w - 1] == ' ' || out[w - 1] == '.')) w--;
    out[w] = '\0';
    if (w == 0) return false;

    const char* ext = strrchr(out, '.');
    if (is_cfg_dir) {
        if (!ext || (strcasecmp(ext, ".cfg") != 0 && strcasecmp(ext, ".csv") != 0 && strcasecmp(ext, ".txt") != 0)) {
            return false;
        }
    } else {
        if (!ext || (strcasecmp(ext, ".wav") != 0 && strcasecmp(ext, ".mp3") != 0 &&
                     strcasecmp(ext, ".ogg") != 0 && strcasecmp(ext, ".flac") != 0)) {
            strncat(out, ".wav", out_sz - strlen(out) - 1);
        }
    }
    return true;
}

static void extract_query_param(const char* req, const char* key, char* out, size_t out_sz) {
    if (!out || out_sz == 0) return;
    out[0] = '\0';
    char needle[32];
    snprintf(needle, sizeof(needle), "%s=", key);
    const char* p = strstr(req, needle);
    if (!p) return;
    p += strlen(needle);
    size_t i = 0;
    while (p[i] && p[i] != ' ' && p[i] != '&' && p[i] != '\r' && p[i] != '\n' && i < out_sz - 1) {
        out[i] = p[i];
        i++;
    }
    out[i] = '\0';
}

static void send_http_simple(int fd, const char* status, const char* ctype, const char* body) {
    if (fd < 0) return;
    if (!body) body = "";
    char hdr[256];
    int blen = (int)strlen(body);
    int hlen = snprintf(hdr, sizeof(hdr),
                        "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %d\r\nConnection: close\r\n\r\n",
                        status, ctype, blen);
    if (hlen > 0) send(fd, hdr, hlen, 0);
    if (blen > 0) send(fd, body, blen, 0);
}

static void update_status_string(void) {
    if (g_media_bridge.upload_in_progress) {
        snprintf(g_media_bridge.status_str, sizeof(g_media_bridge.status_str),
                 "RX: %.22s (%d%%)", g_media_bridge.upload_filename, g_media_bridge.upload_progress_pct);
    } else if (g_media_bridge.music_receiver_enabled && g_media_bridge.spotify_remote_enabled) {
        snprintf(g_media_bridge.status_str, sizeof(g_media_bridge.status_str),
                 g_media_bridge.spotify.active ? "SPOTIFY LIVE + SD :8081" : "BRIDGE ON (SD :8081)");
    } else if (g_media_bridge.music_receiver_enabled) {
        snprintf(g_media_bridge.status_str, sizeof(g_media_bridge.status_str),
                 "SD MGR READY (:8081 | %lu)", (unsigned long)g_media_bridge.uploads_completed);
    } else if (g_media_bridge.spotify_remote_enabled) {
        snprintf(g_media_bridge.status_str, sizeof(g_media_bridge.status_str),
                 g_media_bridge.spotify.active ? "SPOTIFY REMOTE LIVE" : "SPOTIFY WAIT (ESP32)");
    } else if (g_media_bridge.live_weather_enabled) {
        snprintf(g_media_bridge.status_str, sizeof(g_media_bridge.status_str),
                 g_env_grade.live_weather_valid ? g_env_grade.wx_summary_str : "LIVE WX: WAITING");
    } else {
        snprintf(g_media_bridge.status_str, sizeof(g_media_bridge.status_str),
                 "CONNECTED MEDIA: OFF");
    }
}

static void close_active_upload(bool send_ok) {
    if (s_upload_file) {
        fclose(s_upload_file);
        s_upload_file = NULL;
    }
    if (s_tcp_client_fd >= 0) {
        if (send_ok) {
            send_http_simple(s_tcp_client_fd, "200 OK", "text/plain", "OK");
        }
        close(s_tcp_client_fd);
        s_tcp_client_fd = -1;
    }
    s_header_parsed = false;
    s_header_len = 0;
    s_upload_is_cfg = false;
    g_media_bridge.upload_in_progress = false;
}

static int open_udp_bound_socket(uint16_t port) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);

    if (bind(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static bool open_tcp_upload_socket(void) {
    if (s_tcp_listen_fd >= 0) return true;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;

    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(MEDIA_TCP_UPLOAD_PORT);

    if (bind(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0 || listen(fd, 2) < 0) {
        close(fd);
        return false;
    }
    s_tcp_listen_fd = fd;
    return true;
}

static void close_tcp_upload_socket(void) {
    close_active_upload(false);
    if (s_tcp_listen_fd >= 0) {
        close(s_tcp_listen_fd);
        s_tcp_listen_fd = -1;
    }
}

void media_bridge_init(void) {
    LightLock_Init(&s_media_lock);
    memset(&g_media_bridge, 0, sizeof(g_media_bridge));

    // STRICT DEFAULTS: All V3.0 & V3.1 Connected features OFF by default
    g_media_bridge.music_receiver_enabled = false;
    g_media_bridge.spotify_remote_enabled = false;
    g_media_bridge.live_weather_enabled   = false;
    g_media_bridge.source_mode = MEDIA_SOURCE_AUTO;
    g_media_bridge.spotify.volume_pct = 80;
    s_udp_meta_fd = -1;
    s_udp_aux_fd  = open_udp_bound_socket(MEDIA_UDP_AUX_PORT); // Receives on-demand DTC & Weather
    s_tcp_listen_fd = -1;
    s_tcp_client_fd = -1;
    s_upload_file = NULL;
    s_last_hello_ms = 0;

    update_status_string();
}

void media_bridge_cleanup(void) {
    LightLock_Lock(&s_media_lock);
    close_tcp_upload_socket();
    if (s_udp_meta_fd >= 0) { close(s_udp_meta_fd); s_udp_meta_fd = -1; }
    if (s_udp_aux_fd >= 0)  { close(s_udp_aux_fd);  s_udp_aux_fd  = -1; }
    g_media_bridge.music_receiver_enabled = false;
    g_media_bridge.spotify_remote_enabled = false;
    g_media_bridge.live_weather_enabled   = false;
    LightLock_Unlock(&s_media_lock);
}

void media_bridge_set_music_receiver_enabled(bool enabled) {
    LightLock_Lock(&s_media_lock);
    g_media_bridge.music_receiver_enabled = enabled;
    if (enabled) {
        mkdir("sdmc:/music", 0777);
        mkdir(V31_CFG_DIR, 0777);
        if (!open_tcp_upload_socket()) {
            g_media_bridge.music_receiver_enabled = false;
        }
    } else {
        close_tcp_upload_socket();
    }
    update_status_string();
    LightLock_Unlock(&s_media_lock);

    if (enabled) media_bridge_send_raw_cmd(MEDIA_CMD_HELLO, 0);
}

void media_bridge_toggle_music_receiver(void) {
    media_bridge_set_music_receiver_enabled(!g_media_bridge.music_receiver_enabled);
}

bool media_bridge_is_music_receiver_enabled(void) {
    return g_media_bridge.music_receiver_enabled;
}

void media_bridge_set_spotify_remote_enabled(bool enabled) {
    LightLock_Lock(&s_media_lock);
    g_media_bridge.spotify_remote_enabled = enabled;
    if (enabled) {
        if (s_udp_meta_fd < 0) s_udp_meta_fd = open_udp_bound_socket(MEDIA_UDP_META_PORT);
        if (s_udp_meta_fd < 0) g_media_bridge.spotify_remote_enabled = false;
    } else {
        if (s_udp_meta_fd >= 0) { close(s_udp_meta_fd); s_udp_meta_fd = -1; }
        g_media_bridge.spotify.active = false;
        g_media_bridge.spotify.is_playing = false;
    }
    update_status_string();
    LightLock_Unlock(&s_media_lock);

    if (enabled) media_bridge_send_raw_cmd(MEDIA_CMD_HELLO, 0);
}

void media_bridge_toggle_spotify_remote(void) {
    media_bridge_set_spotify_remote_enabled(!g_media_bridge.spotify_remote_enabled);
}

bool media_bridge_is_spotify_remote_enabled(void) {
    return g_media_bridge.spotify_remote_enabled;
}

void media_bridge_set_live_weather_enabled(bool enabled) {
    g_media_bridge.live_weather_enabled = enabled;
    if (!enabled) {
        env_grade_set_live_weather(false, 0.0f, 0.0f, 0, 0.0f);
    }
    media_bridge_send_raw_cmd(MEDIA_CMD_WEATHER_CFG, enabled ? 1 : 0);
    update_status_string();
}

void media_bridge_toggle_live_weather(void) {
    media_bridge_set_live_weather_enabled(!g_media_bridge.live_weather_enabled);
}

bool media_bridge_is_live_weather_enabled(void) {
    return g_media_bridge.live_weather_enabled;
}

void media_bridge_cycle_source_mode(void) {
    g_media_bridge.source_mode = (media_source_mode_t)(((int)g_media_bridge.source_mode + 1) % MEDIA_SOURCE_COUNT);
}

void media_bridge_set_source_mode(media_source_mode_t mode) {
    if (mode >= 0 && mode < MEDIA_SOURCE_COUNT) g_media_bridge.source_mode = mode;
}

const char* media_bridge_get_source_mode_name(void) {
    if (g_media_bridge.source_mode >= 0 && g_media_bridge.source_mode < MEDIA_SOURCE_COUNT) {
        return s_source_names[g_media_bridge.source_mode];
    }
    return "AUTO";
}

bool media_bridge_is_spotify_active(void) {
    if (!g_media_bridge.spotify_remote_enabled) return false;
    if (g_media_bridge.source_mode == MEDIA_SOURCE_SD_LOCAL ||
        g_media_bridge.source_mode == MEDIA_SOURCE_BT_PHONE) return false;
    if (!g_media_bridge.spotify.active) return false;
    if ((osGetTime() - g_media_bridge.spotify.last_rx_ms) > 8000) return false;
    return true;
}

bool media_bridge_send_raw_cmd(media_cmd_t cmd, uint8_t param) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return false;

    esp32_media_cmd_t pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.magic = 0x56574D43; // 'VWMC'
    pkt.cmd   = (uint8_t)cmd;
    pkt.param = param;
    pkt.checksum = media_checksum((const uint8_t*)&pkt, sizeof(pkt) - 2);

    layout_config_t* cfg = layout_get_current();
    const char* ip_str = (cfg && cfg->target_ip[0] != '\0') ? cfg->target_ip : "192.168.4.1";

    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(MEDIA_UDP_CMD_PORT);
    inet_aton(ip_str, &dst.sin_addr);

    ssize_t sent = sendto(fd, &pkt, sizeof(pkt), 0, (struct sockaddr*)&dst, sizeof(dst));
    close(fd);
    return (sent == (ssize_t)sizeof(pkt));
}

bool media_bridge_send_cmd(media_cmd_t cmd, uint8_t param) {
    if (cmd != MEDIA_CMD_HELLO && !g_media_bridge.spotify_remote_enabled) return false;
    return media_bridge_send_raw_cmd(cmd, param);
}

bool media_bridge_send_parked_pin(float lat, float lon) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return false;

    esp32_parked_pin_t pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.magic  = 0x5657504B; // 'VWPK'
    pkt.lat_e7 = (int32_t)(lat * 10000000.0f);
    pkt.lon_e7 = (int32_t)(lon * 10000000.0f);
    pkt.checksum = media_checksum((const uint8_t*)&pkt, sizeof(pkt) - 2);

    layout_config_t* cfg = layout_get_current();
    const char* ip_str = (cfg && cfg->target_ip[0] != '\0') ? cfg->target_ip : "192.168.4.1";

    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(MEDIA_UDP_CMD_PORT);
    inet_aton(ip_str, &dst.sin_addr);

    ssize_t sent = sendto(fd, &pkt, sizeof(pkt), 0, (struct sockaddr*)&dst, sizeof(dst));
    close(fd);
    return (sent == (ssize_t)sizeof(pkt));
}

bool media_bridge_send_maps_pin(float lat, float lon, uint8_t trip_cat, bool push_phone) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return false;

    esp32_maps_pin_req_t pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.magic      = 0x56574750; // 'VWGP'
    pkt.lat_e7     = (int32_t)(lat * 10000000.0f);
    pkt.lon_e7     = (int32_t)(lon * 10000000.0f);
    pkt.trip_cat   = trip_cat;
    pkt.push_phone = push_phone ? 1 : 0;
    pkt.checksum   = media_checksum((const uint8_t*)&pkt, sizeof(pkt) - 2);

    layout_config_t* cfg = layout_get_current();
    const char* ip_str = (cfg && cfg->target_ip[0] != '\0') ? cfg->target_ip : "192.168.4.1";

    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(MEDIA_UDP_CMD_PORT);
    inet_aton(ip_str, &dst.sin_addr);

    ssize_t sent = sendto(fd, &pkt, sizeof(pkt), 0, (struct sockaddr*)&dst, sizeof(dst));
    close(fd);
    return (sent == (ssize_t)sizeof(pkt));
}

static void poll_spotify_udp_locked(u64 now_ms) {
    if (!g_media_bridge.spotify_remote_enabled || s_udp_meta_fd < 0) return;

    esp32_media_packet_t pkt;
    struct sockaddr_in src;
    socklen_t src_len = sizeof(src);
    ssize_t n = recvfrom(s_udp_meta_fd, &pkt, sizeof(pkt), 0, (struct sockaddr*)&src, &src_len);
    if (n == (ssize_t)sizeof(pkt) && pkt.magic == 0x56574D44) {
        uint16_t expected = media_checksum((const uint8_t*)&pkt, sizeof(pkt) - 2);
        if (pkt.checksum == expected) {
            bool was_active = g_media_bridge.spotify.active;
            g_media_bridge.spotify.sta_connected = ((pkt.flags & 0x01) != 0);
            g_media_bridge.spotify.active        = ((pkt.flags & 0x02) != 0);
            g_media_bridge.spotify.is_playing    = ((pkt.flags & 0x04) != 0);
            g_media_bridge.spotify.volume_pct    = pkt.volume_pct;
            g_media_bridge.spotify.progress_ms   = pkt.progress_ms;
            g_media_bridge.spotify.duration_ms   = pkt.duration_ms;
            strncpy(g_media_bridge.spotify.title,  pkt.title,  sizeof(g_media_bridge.spotify.title) - 1);
            strncpy(g_media_bridge.spotify.artist, pkt.artist, sizeof(g_media_bridge.spotify.artist) - 1);
            strncpy(g_media_bridge.spotify.album,  pkt.album,  sizeof(g_media_bridge.spotify.album) - 1);
            g_media_bridge.spotify.title[63]  = '\0';
            g_media_bridge.spotify.artist[63] = '\0';
            g_media_bridge.spotify.album[63]  = '\0';
            g_media_bridge.spotify.last_rx_ms = now_ms;
            if (!was_active && g_media_bridge.spotify.active) {
                led_alerts_trigger_status_pulse();
            }
            update_status_string();
        }
    }

    if (g_media_bridge.spotify.active && (now_ms - g_media_bridge.spotify.last_rx_ms) > 8000) {
        g_media_bridge.spotify.active = false;
        g_media_bridge.spotify.is_playing = false;
        update_status_string();
    }
}

static void poll_aux_udp_locked(void) {
    if (s_udp_aux_fd < 0) return;
    uint8_t buf[64];
    struct sockaddr_in src;
    socklen_t src_len = sizeof(src);
    ssize_t n = recvfrom(s_udp_aux_fd, buf, sizeof(buf), 0, (struct sockaddr*)&src, &src_len);
    if (n < 8) return;

    uint32_t magic = 0;
    memcpy(&magic, buf, 4);
    if (magic == 0x56574454 && n == (ssize_t)sizeof(esp32_dtc_packet_t)) {
        esp32_dtc_packet_t dp;
        memcpy(&dp, buf, sizeof(dp));
        if (dp.checksum == media_checksum(buf, sizeof(dp) - 2)) {
            dtc_scanner_on_raw_codes(dp.codes, (int)dp.count);
        }
    } else if (magic == 0x56575758 && n == (ssize_t)sizeof(esp32_weather_packet_t)) {
        esp32_weather_packet_t wp;
        memcpy(&wp, buf, sizeof(wp));
        if (g_media_bridge.live_weather_enabled && wp.checksum == media_checksum(buf, sizeof(wp) - 2)) {
            env_grade_set_live_weather(wp.valid != 0,
                                       (float)wp.temp_c_x10 / 10.0f,
                                       (float)wp.precip_mm_x10 / 10.0f,
                                       wp.wmo_code,
                                       (float)wp.wind_kmh_x10 / 10.0f);
            update_status_string();
        }
    }
}

// #10 Unified Wireless SD Manager (Path-Jailed to sdmc:/music & sdmc:/3ds/jetta_telemetry_v3_2_bluetooth)
static bool handle_quick_file_mgmt_locked(const char* hdr, bool* out_music_changed) {
    char dir_arg[16], name_arg[96], clean[64];
    extract_query_param(hdr, "dir", dir_arg, sizeof(dir_arg));
    bool is_cfg = (strcmp(dir_arg, "cfg") == 0);
    const char* base_dir = is_cfg ? V31_CFG_DIR : "sdmc:/music";

    if (strncmp(hdr, "GET /list", 9) == 0) {
        char body[2048];
        size_t pos = 0;
        body[0] = '\0';
        DIR* d = opendir(base_dir);
        if (d) {
            struct dirent* ent;
            while ((ent = readdir(d)) != NULL && pos < sizeof(body) - 80) {
                if (ent->d_name[0] == '.') continue;
                pos += (size_t)snprintf(body + pos, sizeof(body) - pos, "%s\n", ent->d_name);
            }
            closedir(d);
        }
        send_http_simple(s_tcp_client_fd, "200 OK", "text/plain", body);
        close_active_upload(false);
        return true;
    }

    if (strncmp(hdr, "DELETE /delete", 14) == 0 || strncmp(hdr, "POST /delete", 12) == 0) {
        extract_query_param(hdr, "name", name_arg, sizeof(name_arg));
        if (sanitize_jailed_filename(name_arg, is_cfg, clean, sizeof(clean))) {
            char full[160];
            snprintf(full, sizeof(full), "%s/%s", base_dir, clean);
            if (remove(full) == 0) {
                send_http_simple(s_tcp_client_fd, "200 OK", "text/plain", "DELETED");
                if (!is_cfg && out_music_changed) *out_music_changed = true;
            } else {
                send_http_simple(s_tcp_client_fd, "404 Not Found", "text/plain", "FILE NOT FOUND");
            }
        } else {
            send_http_simple(s_tcp_client_fd, "400 Bad Request", "text/plain", "INVALID FILENAME");
        }
        close_active_upload(false);
        return true;
    }

    if (strncmp(hdr, "GET /download", 13) == 0) {
        extract_query_param(hdr, "name", name_arg, sizeof(name_arg));
        if (sanitize_jailed_filename(name_arg, is_cfg, clean, sizeof(clean))) {
            char full[160];
            snprintf(full, sizeof(full), "%s/%s", base_dir, clean);
            FILE* f = fopen(full, "rb");
            if (f) {
                char buf[3584];
                size_t rd = fread(buf, 1, sizeof(buf) - 1, f);
                buf[rd] = '\0';
                fclose(f);
                send_http_simple(s_tcp_client_fd, "200 OK", "text/plain", buf);
            } else {
                send_http_simple(s_tcp_client_fd, "404 Not Found", "text/plain", "NOT FOUND");
            }
        } else {
            send_http_simple(s_tcp_client_fd, "400 Bad Request", "text/plain", "INVALID FILENAME");
        }
        close_active_upload(false);
        return true;
    }

    return false;
}

static bool poll_tcp_upload_locked(bool* out_cfg_reload) {
    if (!g_media_bridge.music_receiver_enabled || s_tcp_listen_fd < 0) return false;
    bool music_changed = false;

    if (s_tcp_client_fd < 0) {
        struct sockaddr_in cli;
        socklen_t cli_len = sizeof(cli);
        int fd = accept(s_tcp_listen_fd, (struct sockaddr*)&cli, &cli_len);
        if (fd >= 0) {
            int flags = fcntl(fd, F_GETFL, 0);
            if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);
            s_tcp_client_fd = fd;
            s_header_parsed = false;
            s_header_len = 0;
            s_upload_is_cfg = false;
            g_media_bridge.upload_in_progress = true;
            g_media_bridge.upload_bytes_received = 0;
            g_media_bridge.upload_content_length = 0;
            g_media_bridge.upload_progress_pct = 0;
            strncpy(g_media_bridge.upload_filename, "receiving...", sizeof(g_media_bridge.upload_filename) - 1);
            update_status_string();
        }
        return false;
    }

    uint8_t chunk[8192];
    ssize_t n = recv(s_tcp_client_fd, chunk, sizeof(chunk), 0);
    if (n > 0) {
        if (!s_header_parsed) {
            int space = (int)sizeof(s_header_buf) - 1 - s_header_len;
            int to_copy = (n < space) ? (int)n : space;
            if (to_copy > 0) {
                memcpy(s_header_buf + s_header_len, chunk, to_copy);
                s_header_len += to_copy;
                s_header_buf[s_header_len] = '\0';
            }
            char* hdr_end = strstr(s_header_buf, "\r\n\r\n");
            if (hdr_end) {
                s_header_parsed = true;
                if (handle_quick_file_mgmt_locked(s_header_buf, &music_changed)) {
                    update_status_string();
                    return music_changed;
                }

                int hdr_bytes = (int)(hdr_end - s_header_buf) + 4;
                char dir_arg[16], raw_name[96];
                extract_query_param(s_header_buf, "dir", dir_arg, sizeof(dir_arg));
                extract_query_param(s_header_buf, "name", raw_name, sizeof(raw_name));
                s_upload_is_cfg = (strcmp(dir_arg, "cfg") == 0);

                char* cl_hdr = strstr(s_header_buf, "Content-Length:");
                if (!cl_hdr) cl_hdr = strstr(s_header_buf, "content-length:");
                if (cl_hdr) g_media_bridge.upload_content_length = (uint32_t)strtoul(cl_hdr + 15, NULL, 10);

                if (!sanitize_jailed_filename(raw_name[0] ? raw_name : "track.wav", s_upload_is_cfg,
                                              g_media_bridge.upload_filename, sizeof(g_media_bridge.upload_filename))) {
                    send_http_simple(s_tcp_client_fd, "400 Bad Request", "text/plain", "INVALID FILENAME");
                    close_active_upload(false);
                    update_status_string();
                    return false;
                }

                char full_path[160];
                snprintf(full_path, sizeof(full_path), "%s/%s",
                         s_upload_is_cfg ? V31_CFG_DIR : "sdmc:/music", g_media_bridge.upload_filename);
                s_upload_file = fopen(full_path, "wb");
                if (!s_upload_file) {
                    close_active_upload(false);
                    update_status_string();
                    return false;
                }

                int body_in_hdr = s_header_len - hdr_bytes;
                if (body_in_hdr > 0) {
                    fwrite(s_header_buf + hdr_bytes, 1, body_in_hdr, s_upload_file);
                    g_media_bridge.upload_bytes_received += (uint32_t)body_in_hdr;
                }
                if (n > to_copy) {
                    fwrite(chunk + to_copy, 1, (size_t)(n - to_copy), s_upload_file);
                    g_media_bridge.upload_bytes_received += (uint32_t)(n - to_copy);
                }
            }
        } else if (s_upload_file) {
            fwrite(chunk, 1, (size_t)n, s_upload_file);
            g_media_bridge.upload_bytes_received += (uint32_t)n;
        }

        if (g_media_bridge.upload_content_length > 0) {
            int pct = (int)(((u64)g_media_bridge.upload_bytes_received * 100ULL) / g_media_bridge.upload_content_length);
            if (pct > 100) pct = 100;
            g_media_bridge.upload_progress_pct = pct;
        } else {
            g_media_bridge.upload_progress_pct = (int)((g_media_bridge.upload_bytes_received / 10240) % 100);
        }
        update_status_string();
    } else if (n == 0) {
        bool ok = (s_upload_file && g_media_bridge.upload_bytes_received > 0);
        bool was_cfg = s_upload_is_cfg;
        if (ok) {
            g_media_bridge.upload_progress_pct = 100;
            g_media_bridge.uploads_completed++;
            if (was_cfg) {
                if (out_cfg_reload) *out_cfg_reload = true;
            } else {
                music_changed = true;
            }
        }
        close_active_upload(ok);
        update_status_string();
    } else if (errno != EAGAIN && errno != EWOULDBLOCK) {
        close_active_upload(false);
        update_status_string();
    }

    return music_changed;
}

void media_bridge_update(void) {
    u64 now_ms = osGetTime();
    if ((g_media_bridge.music_receiver_enabled || g_media_bridge.spotify_remote_enabled ||
         g_media_bridge.live_weather_enabled) &&
        (s_last_hello_ms == 0 || (now_ms - s_last_hello_ms) >= 10000)) {
        s_last_hello_ms = now_ms;
        media_bridge_send_raw_cmd(MEDIA_CMD_HELLO, 0);
    }

    bool music_changed = false;
    bool cfg_reload    = false;
    LightLock_Lock(&s_media_lock);
    poll_aux_udp_locked();
    if (g_media_bridge.spotify_remote_enabled) {
        poll_spotify_udp_locked(now_ms);
    }
    if (g_media_bridge.music_receiver_enabled) {
        music_changed = poll_tcp_upload_locked(&cfg_reload);
    }
    LightLock_Unlock(&s_media_lock);

    if (music_changed) {
        audio_rescan_sd_music();
        led_alerts_trigger_status_pulse();
    }
    if (cfg_reload) {
        safety_camera_load_sd(V31_CFG_DIR "/cameras.csv");
        drive_profiles_load_from_sd();
        led_alerts_trigger_status_pulse();
    }
}
