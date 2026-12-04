#include "media_bridge.h"
#include "audio_player.h"
#include "layout_manager.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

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
#pragma pack(pop)

media_bridge_state_t g_media_bridge;

static LightLock s_media_lock;
static int       s_udp_meta_fd = -1;
static int       s_tcp_listen_fd = -1;
static int       s_tcp_client_fd = -1;
static FILE*     s_upload_file = NULL;
static bool      s_header_parsed = false;
static char      s_header_buf[1024];
static int       s_header_len = 0;
static u64       s_last_hello_ms = 0;

static const char* s_source_names[MEDIA_SOURCE_COUNT] = {
    "AUTO",
    "SPOTIFY",
    "SD LOCAL"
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

static void sanitize_upload_filename(const char* raw, char* out, size_t out_sz) {
    if (!out || out_sz < 16) return;
    char tmp[128];
    strncpy(tmp, raw ? raw : "track.wav", sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';
    url_decode_str(tmp);

    // Strip any directory prefix (/ or \)
    const char* base = tmp;
    for (const char* p = tmp; *p; p++) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }

    size_t w = 0;
    for (const char* p = base; *p && w < out_sz - 6; p++) {
        unsigned char c = (unsigned char)*p;
        if (isalnum(c) || c == '_' || c == '-' || c == '.' || c == ' ') {
            if (c == '.' && w > 0 && out[w - 1] == '.') continue; // Prevent ".." traversal
            out[w++] = (char)c;
        }
    }
    while (w > 0 && (out[w - 1] == ' ' || out[w - 1] == '.')) w--;
    out[w] = '\0';

    if (w == 0) {
        snprintf(out, out_sz, "track_%lu.wav", (unsigned long)(osGetTime() & 0xFFFF));
        return;
    }

    // Ensure valid audio extension
    const char* ext = strrchr(out, '.');
    if (!ext || (strcasecmp(ext, ".wav") != 0 && strcasecmp(ext, ".mp3") != 0 &&
                 strcasecmp(ext, ".ogg") != 0 && strcasecmp(ext, ".flac") != 0)) {
        strncat(out, ".wav", out_sz - strlen(out) - 1);
    }
}

static void update_status_string(void) {
    if (g_media_bridge.upload_in_progress) {
        snprintf(g_media_bridge.status_str, sizeof(g_media_bridge.status_str),
                 "RX: %.22s (%d%%)", g_media_bridge.upload_filename, g_media_bridge.upload_progress_pct);
    } else if (g_media_bridge.music_receiver_enabled && g_media_bridge.spotify_remote_enabled) {
        snprintf(g_media_bridge.status_str, sizeof(g_media_bridge.status_str),
                 g_media_bridge.spotify.active ? "SPOTIFY LIVE + DROP :8081" : "BRIDGE ON (DROP :8081)");
    } else if (g_media_bridge.music_receiver_enabled) {
        snprintf(g_media_bridge.status_str, sizeof(g_media_bridge.status_str),
                 "SD DROP READY (:8081 | %lu)", (unsigned long)g_media_bridge.uploads_completed);
    } else if (g_media_bridge.spotify_remote_enabled) {
        snprintf(g_media_bridge.status_str, sizeof(g_media_bridge.status_str),
                 g_media_bridge.spotify.active ? "SPOTIFY REMOTE LIVE" : "SPOTIFY WAIT (ESP32)");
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
            const char* resp = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nOK";
            send(s_tcp_client_fd, resp, (int)strlen(resp), 0);
        }
        close(s_tcp_client_fd);
        s_tcp_client_fd = -1;
    }
    s_header_parsed = false;
    s_header_len = 0;
    g_media_bridge.upload_in_progress = false;
}

static bool open_udp_meta_socket(void) {
    if (s_udp_meta_fd >= 0) return true;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return false;

    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(MEDIA_UDP_META_PORT);

    if (bind(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        close(fd);
        return false;
    }
    s_udp_meta_fd = fd;
    return true;
}

static void close_udp_meta_socket(void) {
    if (s_udp_meta_fd >= 0) {
        close(s_udp_meta_fd);
        s_udp_meta_fd = -1;
    }
    g_media_bridge.spotify.active = false;
    g_media_bridge.spotify.is_playing = false;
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

    // STRICT DEFAULTS: Both Option 1 and Option 2 are OFF by default
    g_media_bridge.music_receiver_enabled = false;
    g_media_bridge.spotify_remote_enabled = false;
    g_media_bridge.source_mode = MEDIA_SOURCE_AUTO;
    g_media_bridge.spotify.volume_pct = 80;
    s_udp_meta_fd = -1;
    s_tcp_listen_fd = -1;
    s_tcp_client_fd = -1;
    s_upload_file = NULL;
    s_last_hello_ms = 0;

    update_status_string();
}

void media_bridge_cleanup(void) {
    LightLock_Lock(&s_media_lock);
    close_tcp_upload_socket();
    close_udp_meta_socket();
    g_media_bridge.music_receiver_enabled = false;
    g_media_bridge.spotify_remote_enabled = false;
    LightLock_Unlock(&s_media_lock);
}

void media_bridge_set_music_receiver_enabled(bool enabled) {
    LightLock_Lock(&s_media_lock);
    g_media_bridge.music_receiver_enabled = enabled;
    if (enabled) {
        mkdir("sdmc:/music", 0777);
        if (!open_tcp_upload_socket()) {
            g_media_bridge.music_receiver_enabled = false;
        }
    } else {
        close_tcp_upload_socket();
    }
    update_status_string();
    LightLock_Unlock(&s_media_lock);

    if (enabled) {
        media_bridge_send_cmd(MEDIA_CMD_HELLO, 0);
    }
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
        if (!open_udp_meta_socket()) {
            g_media_bridge.spotify_remote_enabled = false;
        }
    } else {
        close_udp_meta_socket();
    }
    update_status_string();
    LightLock_Unlock(&s_media_lock);

    if (enabled) {
        media_bridge_send_cmd(MEDIA_CMD_HELLO, 0);
    }
}

void media_bridge_toggle_spotify_remote(void) {
    media_bridge_set_spotify_remote_enabled(!g_media_bridge.spotify_remote_enabled);
}

bool media_bridge_is_spotify_remote_enabled(void) {
    return g_media_bridge.spotify_remote_enabled;
}

void media_bridge_cycle_source_mode(void) {
    g_media_bridge.source_mode = (media_source_mode_t)(((int)g_media_bridge.source_mode + 1) % MEDIA_SOURCE_COUNT);
}

void media_bridge_set_source_mode(media_source_mode_t mode) {
    if (mode >= 0 && mode < MEDIA_SOURCE_COUNT) {
        g_media_bridge.source_mode = mode;
    }
}

const char* media_bridge_get_source_mode_name(void) {
    if (g_media_bridge.source_mode >= 0 && g_media_bridge.source_mode < MEDIA_SOURCE_COUNT) {
        return s_source_names[g_media_bridge.source_mode];
    }
    return "AUTO";
}

bool media_bridge_is_spotify_active(void) {
    if (!g_media_bridge.spotify_remote_enabled) return false;
    if (g_media_bridge.source_mode == MEDIA_SOURCE_SD_LOCAL) return false;
    if (!g_media_bridge.spotify.active) return false;
    if ((osGetTime() - g_media_bridge.spotify.last_rx_ms) > 8000) return false;
    return true;
}

bool media_bridge_send_cmd(media_cmd_t cmd, uint8_t param) {
    if (cmd != MEDIA_CMD_HELLO && !g_media_bridge.spotify_remote_enabled) return false;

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

static void poll_spotify_udp_locked(u64 now_ms) {
    if (!g_media_bridge.spotify_remote_enabled || s_udp_meta_fd < 0) return;

    esp32_media_packet_t pkt;
    struct sockaddr_in src;
    socklen_t src_len = sizeof(src);
    ssize_t n = recvfrom(s_udp_meta_fd, &pkt, sizeof(pkt), 0, (struct sockaddr*)&src, &src_len);
    if (n == (ssize_t)sizeof(pkt) && pkt.magic == 0x56574D44) {
        uint16_t expected = media_checksum((const uint8_t*)&pkt, sizeof(pkt) - 2);
        if (pkt.checksum == expected) {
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
            update_status_string();
        }
    }

    if (g_media_bridge.spotify.active && (now_ms - g_media_bridge.spotify.last_rx_ms) > 8000) {
        g_media_bridge.spotify.active = false;
        g_media_bridge.spotify.is_playing = false;
        update_status_string();
    }
}

static bool poll_tcp_upload_locked(void) {
    if (!g_media_bridge.music_receiver_enabled || s_tcp_listen_fd < 0) return false;
    bool completed_now = false;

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
            g_media_bridge.upload_in_progress = true;
            g_media_bridge.upload_bytes_received = 0;
            g_media_bridge.upload_content_length = 0;
            g_media_bridge.upload_progress_pct = 0;
            strncpy(g_media_bridge.upload_filename, "receiving...", sizeof(g_media_bridge.upload_filename) - 1);
            update_status_string();
        }
        return false;
    }

    // Stream non-blocking 8 KB chunks to sdmc:/music/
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
                int hdr_bytes = (int)(hdr_end - s_header_buf) + 4;

                // Extract ?name=
                char raw_name[96] = "track.wav";
                char* name_q = strstr(s_header_buf, "name=");
                if (name_q) {
                    name_q += 5;
                    int idx = 0;
                    while (name_q[idx] && name_q[idx] != ' ' && name_q[idx] != '&' &&
                           name_q[idx] != '\r' && name_q[idx] != '\n' && idx < 95) {
                        raw_name[idx] = name_q[idx];
                        idx++;
                    }
                    raw_name[idx] = '\0';
                }

                // Extract optional Content-Length
                char* cl_hdr = strstr(s_header_buf, "Content-Length:");
                if (!cl_hdr) cl_hdr = strstr(s_header_buf, "content-length:");
                if (cl_hdr) {
                    g_media_bridge.upload_content_length = (uint32_t)strtoul(cl_hdr + 15, NULL, 10);
                }

                sanitize_upload_filename(raw_name, g_media_bridge.upload_filename, sizeof(g_media_bridge.upload_filename));
                char full_path[128];
                snprintf(full_path, sizeof(full_path), "sdmc:/music/%s", g_media_bridge.upload_filename);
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
        // Stream EOF -> file complete!
        if (s_upload_file && g_media_bridge.upload_bytes_received > 0) {
            g_media_bridge.upload_progress_pct = 100;
            g_media_bridge.uploads_completed++;
            completed_now = true;
        }
        close_active_upload(completed_now);
        update_status_string();
    } else if (errno != EAGAIN && errno != EWOULDBLOCK) {
        close_active_upload(false);
        update_status_string();
    }

    return completed_now;
}

void media_bridge_update(void) {
    if (!g_media_bridge.music_receiver_enabled && !g_media_bridge.spotify_remote_enabled) {
        return;
    }

    u64 now_ms = osGetTime();
    if (s_last_hello_ms == 0 || (now_ms - s_last_hello_ms) >= 10000) {
        s_last_hello_ms = now_ms;
        media_bridge_send_cmd(MEDIA_CMD_HELLO, 0);
    }

    bool rescan_needed = false;
    LightLock_Lock(&s_media_lock);
    poll_spotify_udp_locked(now_ms);
    rescan_needed = poll_tcp_upload_locked();
    LightLock_Unlock(&s_media_lock);

    if (rescan_needed) {
        audio_rescan_sd_music();
    }
}
