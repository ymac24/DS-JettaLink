#include "bt_bridge.h"
#include "audio_player.h"
#include "layout_manager.h"
#include "media_bridge.h"
#include "led_alerts.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <math.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define BT_NDSP_SLOTS       4
#define BT_PCM_SLOT_BYTES   4096
#define BT_MICU_BUF_BYTES   0x30000

#pragma pack(push, 1)
typedef struct {
    uint32_t magic;       // 0x56574241 ('VWBA')
    uint16_t seq;
    uint8_t  flags;       // bit 0: BT_AUDIO_FLAG_CALL_MONO
    uint8_t  channels;    // 1 or 2
    uint16_t sample_rate; // 44100 or 8000
    uint16_t payload_len; // bytes in data[] (<= 512)
    int16_t  pred_l;
    int8_t   idx_l;
    int16_t  pred_r;
    int8_t   idx_r;
    uint8_t  data[512];
    uint16_t checksum;
} bt_audio_packet_t;

typedef struct {
    uint32_t magic;       // 0x56574255 ('VWBU')
    uint16_t seq;
    uint16_t sample_rate; // 8180 or 8000
    uint16_t payload_len; // bytes in data[] (<= 256)
    int16_t  pred;
    int8_t   idx;
    uint8_t  flags;       // bit 0: unmuted
    uint8_t  data[256];
    uint16_t checksum;
} bt_mic_uplink_packet_t;

typedef struct {
    uint32_t magic;       // 0x5657424D ('VWBM')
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
} bt_meta_packet_t;

typedef struct {
    uint32_t magic;             // 0x56574243 ('VWBC')
    uint8_t  call_state;
    uint8_t  active_mic_mode;
    uint8_t  muted;
    uint8_t  audio_connected;
    uint16_t call_duration_sec;
    uint16_t seq;
    char     caller_id[64];
    char     caller_name[64];
    uint16_t checksum;
} bt_call_packet_t;

typedef struct {
    uint32_t magic;    // 0x56574254 ('VWBT')
    uint8_t  cmd;
    uint8_t  param;
    uint16_t seq;
    uint16_t checksum;
} bt_cmd_packet_t;
#pragma pack(pop)

// IMA-ADPCM lookup tables (matched byte-for-byte with ESP32 firmwares)
static const int8_t s_ima_index_table[16] = {
    -1, -1, -1, -1, 2, 4, 6, 8,
    -1, -1, -1, -1, 2, 4, 6, 8
};

static const uint16_t s_ima_step_table[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
    253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
    3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487,
    12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};

typedef struct {
    int32_t pred;
    int8_t  idx;
} ima_dec_state_t;

bt_bridge_state_t g_bt_bridge;

static LightLock   s_bt_lock;
static int         s_udp_audio_fd   = -1;
static int         s_udp_ctrl_fd    = -1;
static uint32_t    s_peer_ip_addr   = 0; // Network byte order when learned
static uint16_t    s_cmd_seq        = 0;
static uint16_t    s_mic_seq        = 0;
static u64         s_last_hello_ms  = 0;

// NDSP Channel 3 playback state
static ndspWaveBuf s_bt_wbuf[BT_NDSP_SLOTS];
static uint8_t*    s_bt_pcm_buf[BT_NDSP_SLOTS] = { NULL, NULL, NULL, NULL };
static uint8_t     s_ndsp_channels  = 2;
static uint16_t    s_ndsp_rate      = 44100;
static int         s_ndsp_slot_idx  = 0;

// Software half-duplex echo suppressor state
static volatile int32_t s_rx_voice_rms    = 0;
static volatile u64     s_last_rx_voice_ms = 0;

// Lazy MICU capture state (Mic A: BT_MIC_3DS)
static u8*         s_mic_shared_mem   = NULL;
static u32         s_mic_data_size    = 0;
static u32         s_mic_read_offset  = 0;
static bool        s_mic_hw_running   = false;
static ima_dec_state_t s_mic_enc      = { 0, 0 };

static const char* s_mic_mode_names[BT_MIC_COUNT] = {
    "Mic A: 3DS Built-in Mic",
    "Mic B: ESP32 INMP441 I2S",
    "Mic C: Phone Handoff"
};

static const char* s_mic_short_labels[BT_MIC_COUNT] = {
    "3DS MIC",
    "ESP-I2S",
    "PHONE"
};

static uint16_t bt_checksum(const uint8_t* ptr, size_t len) {
    uint16_t sum = 0;
    for (size_t i = 0; i < len; i++) sum += ptr[i];
    return sum;
}

static inline int16_t ima_decode_nibble(uint8_t nibble, ima_dec_state_t* st) {
    int32_t step = s_ima_step_table[st->idx];
    int32_t delta = step >> 3;
    if (nibble & 4) delta += step;
    if (nibble & 2) delta += (step >> 1);
    if (nibble & 1) delta += (step >> 2);
    if (nibble & 8) st->pred -= delta;
    else st->pred += delta;
    if (st->pred > 32767) st->pred = 32767;
    if (st->pred < -32768) st->pred = -32768;

    int ni = st->idx + s_ima_index_table[nibble & 0x0F];
    if (ni < 0) ni = 0;
    if (ni > 88) ni = 88;
    st->idx = (int8_t)ni;
    return (int16_t)st->pred;
}

static inline uint8_t ima_encode_sample(int16_t sample, ima_dec_state_t* st) {
    int32_t step = s_ima_step_table[st->idx];
    int32_t diff = (int32_t)sample - st->pred;
    uint8_t nib = 0;
    if (diff < 0) {
        nib = 8;
        diff = -diff;
    }
    int32_t delta = step >> 3;
    if (diff >= step) { nib |= 4; diff -= step; delta += step; }
    if (diff >= (step >> 1)) { nib |= 2; diff -= (step >> 1); delta += (step >> 1); }
    if (diff >= (step >> 2)) { nib |= 1; delta += (step >> 2); }
    st->pred += (nib & 8) ? -delta : delta;
    if (st->pred > 32767) st->pred = 32767;
    if (st->pred < -32768) st->pred = -32768;

    int ni = st->idx + s_ima_index_table[nib];
    if (ni < 0) ni = 0;
    if (ni > 88) ni = 88;
    st->idx = (int8_t)ni;
    return nib & 0x0F;
}

static int open_nonblock_udp_socket(uint16_t port) {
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

static void apply_ndsp_chn3_mix(void) {
    if (!g_audio.is_initialized) return;
    float vol = g_bt_bridge.bt_volume;
    if (g_bt_bridge.call_state == BT_CALL_ACTIVE) {
        // Keep incoming voice intelligible on both speakers during active phone calls
        float mix[12] = { vol, vol, 0 };
        ndspChnSetMix(BT_NDSP_CHANNEL, mix);
    } else {
        float mix[12] = { 0 };
        mix[0] = vol * g_audio.current_duck_multiplier;
        mix[1] = g_audio.driver_front_left_duck_only ?
                 vol : (vol * g_audio.current_duck_multiplier);
        ndspChnSetMix(BT_NDSP_CHANNEL, mix);
    }
}

static void ensure_ndsp_chn3_format(uint8_t channels, uint16_t rate) {
    if (!g_audio.is_initialized) return;
    if (channels != 1 && channels != 2) channels = 2;
    if (rate < 8000 || rate > 48000) rate = 44100;
    if (s_ndsp_channels == channels && s_ndsp_rate == rate) return;

    ndspChnWaveBufClear(BT_NDSP_CHANNEL);
    ndspChnSetInterp(BT_NDSP_CHANNEL, (channels == 1) ? NDSP_INTERP_LINEAR : NDSP_INTERP_POLYPHASE);
    ndspChnSetRate(BT_NDSP_CHANNEL, (float)rate);
    ndspChnSetFormat(BT_NDSP_CHANNEL, (channels == 1) ? NDSP_FORMAT_MONO_PCM16 : NDSP_FORMAT_STEREO_PCM16);
    s_ndsp_channels = channels;
    s_ndsp_rate = rate;
    apply_ndsp_chn3_mix();
}

static void stop_micu_capture_locked(void) {
    if (s_mic_hw_running) {
        MICU_StopSampling();
        micExit();
        s_mic_hw_running = false;
    }
    if (s_mic_shared_mem) {
        free(s_mic_shared_mem);
        s_mic_shared_mem = NULL;
    }
    s_mic_data_size = 0;
    s_mic_read_offset = 0;
}

static void start_micu_capture_locked(void) {
    if (s_mic_hw_running) return;
    if (!s_mic_shared_mem) {
        s_mic_shared_mem = (u8*)memalign(0x1000, BT_MICU_BUF_BYTES);
        if (!s_mic_shared_mem) return;
        memset(s_mic_shared_mem, 0, BT_MICU_BUF_BYTES);
    }
    if (R_FAILED(micInit(s_mic_shared_mem, BT_MICU_BUF_BYTES))) {
        free(s_mic_shared_mem);
        s_mic_shared_mem = NULL;
        return;
    }
    MICU_SetGain(0x45);
    MICU_SetClamp(true);
    s_mic_data_size = micGetSampleDataSize() & ~3U;
    if (s_mic_data_size < 1024) {
        micExit();
        free(s_mic_shared_mem);
        s_mic_shared_mem = NULL;
        return;
    }
    if (R_SUCCEEDED(MICU_StartSampling(MICU_ENCODING_PCM16_SIGNED, MICU_SAMPLE_RATE_8180, 0, s_mic_data_size, true))) {
        s_mic_read_offset = micGetLastSampleOffset() & ~3U;
        s_mic_hw_running = true;
        s_mic_enc.pred = 0;
        s_mic_enc.idx = 0;
    } else {
        micExit();
        free(s_mic_shared_mem);
        s_mic_shared_mem = NULL;
    }
}

static void update_bt_status_string(void) {
    if (!g_bt_bridge.bt_audio_enabled && !g_bt_bridge.bt_calls_enabled) {
        snprintf(g_bt_bridge.status_str, sizeof(g_bt_bridge.status_str), "BT PHONE: OFF");
    } else if (g_bt_bridge.call_state == BT_CALL_INCOMING) {
        snprintf(g_bt_bridge.status_str, sizeof(g_bt_bridge.status_str), "INCOMING CALL: %.24s", g_bt_bridge.caller_id);
    } else if (g_bt_bridge.call_state == BT_CALL_ACTIVE) {
        snprintf(g_bt_bridge.status_str, sizeof(g_bt_bridge.status_str), "IN CALL (%s)",
                 bt_bridge_get_mic_short_label(g_bt_bridge.mic_mode));
    } else if (g_bt_bridge.phone_connected) {
        snprintf(g_bt_bridge.status_str, sizeof(g_bt_bridge.status_str),
                 g_bt_bridge.a2dp_streaming ? "BT AUX STREAMING" : "BT PHONE READY");
    } else if (g_bt_bridge.esp_bt_node_online) {
        snprintf(g_bt_bridge.status_str, sizeof(g_bt_bridge.status_str), "WAIT FOR PHONE PAIR");
    } else {
        snprintf(g_bt_bridge.status_str, sizeof(g_bt_bridge.status_str), "WAIT FOR ESP32 BT NODE");
    }
}

static bool send_udp_to_bt_node(uint16_t port, const void* data, size_t len) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return false;

    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));

    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(port);

    if (s_peer_ip_addr != 0) {
        dst.sin_addr.s_addr = s_peer_ip_addr;
        ssize_t sent = sendto(fd, data, len, 0, (struct sockaddr*)&dst, sizeof(dst));
        close(fd);
        return (sent == (ssize_t)len);
    }

    // Broadcast across SoftAP subnet so either Board #2 (192.168.4.x) or Board #1 (192.168.4.1) hears it
    layout_config_t* cfg = layout_get_current();
    const char* primary_ip = (cfg && cfg->target_ip[0] != '\0') ? cfg->target_ip : "192.168.4.1";
    inet_aton(primary_ip, &dst.sin_addr);
    sendto(fd, data, len, 0, (struct sockaddr*)&dst, sizeof(dst));

    inet_aton("192.168.4.255", &dst.sin_addr);
    ssize_t sent = sendto(fd, data, len, 0, (struct sockaddr*)&dst, sizeof(dst));
    close(fd);
    return (sent == (ssize_t)len);
}

static void open_sockets_if_needed_locked(void) {
    if (!g_bt_bridge.bt_audio_enabled && !g_bt_bridge.bt_calls_enabled) return;
    if (s_udp_ctrl_fd < 0) {
        s_udp_ctrl_fd = open_nonblock_udp_socket(BT_UDP_CTRL_PORT);
    }
    if (s_udp_audio_fd < 0) {
        s_udp_audio_fd = open_nonblock_udp_socket(BT_UDP_AUDIO_RX_PORT);
    }
}

static void close_sockets_if_disabled_locked(void) {
    if (g_bt_bridge.bt_audio_enabled || g_bt_bridge.bt_calls_enabled) return;
    stop_micu_capture_locked();
    if (g_audio.is_initialized) {
        ndspChnWaveBufClear(BT_NDSP_CHANNEL);
    }
    if (s_udp_audio_fd >= 0) { close(s_udp_audio_fd); s_udp_audio_fd = -1; }
    if (s_udp_ctrl_fd >= 0)  { close(s_udp_ctrl_fd);  s_udp_ctrl_fd  = -1; }
    g_bt_bridge.esp_bt_node_online = false;
    g_bt_bridge.phone_connected    = false;
    g_bt_bridge.a2dp_streaming     = false;
    g_bt_bridge.avrcp_playing      = false;
    g_bt_bridge.call_state         = BT_CALL_IDLE;
}

void bt_bridge_init(void) {
    LightLock_Init(&s_bt_lock);
    memset(&g_bt_bridge, 0, sizeof(g_bt_bridge));
    memset(s_bt_wbuf, 0, sizeof(s_bt_wbuf));

    // STRICT DEFAULTS: Off until user opts in; Mic A (3DS Lid Mic) default
    g_bt_bridge.bt_audio_enabled = false;
    g_bt_bridge.bt_calls_enabled = false;
    g_bt_bridge.mic_mode         = BT_MIC_3DS;
    g_bt_bridge.bt_volume        = 0.85f;
    g_bt_bridge.phone_volume_pct = 80;
    snprintf(g_bt_bridge.track_title, sizeof(g_bt_bridge.track_title), "Not Connected");
    snprintf(g_bt_bridge.track_artist, sizeof(g_bt_bridge.track_artist), "Pair VW Jetta 3DS BT");
    snprintf(g_bt_bridge.caller_id, sizeof(g_bt_bridge.caller_id), "Unknown Caller");
    snprintf(g_bt_bridge.peer_ip_str, sizeof(g_bt_bridge.peer_ip_str), "Auto-Discover");

    if (g_audio.is_initialized) {
        ndspChnReset(BT_NDSP_CHANNEL);
        ndspChnSetInterp(BT_NDSP_CHANNEL, NDSP_INTERP_POLYPHASE);
        ndspChnSetRate(BT_NDSP_CHANNEL, 44100.0f);
        ndspChnSetFormat(BT_NDSP_CHANNEL, NDSP_FORMAT_STEREO_PCM16);
        s_ndsp_channels = 2;
        s_ndsp_rate = 44100;
        for (int i = 0; i < BT_NDSP_SLOTS; i++) {
            s_bt_pcm_buf[i] = (uint8_t*)linearAlloc(BT_PCM_SLOT_BYTES);
        }
        apply_ndsp_chn3_mix();
    }

    update_bt_status_string();
}

void bt_bridge_cleanup(void) {
    LightLock_Lock(&s_bt_lock);
    g_bt_bridge.bt_audio_enabled = false;
    g_bt_bridge.bt_calls_enabled = false;
    close_sockets_if_disabled_locked();
    for (int i = 0; i < BT_NDSP_SLOTS; i++) {
        if (s_bt_pcm_buf[i]) {
            linearFree(s_bt_pcm_buf[i]);
            s_bt_pcm_buf[i] = NULL;
        }
    }
    if (g_audio.is_initialized) {
        ndspChnReset(BT_NDSP_CHANNEL);
    }
    LightLock_Unlock(&s_bt_lock);
}

static void process_ctrl_packet_locked(const uint8_t* raw, ssize_t len, uint32_t src_addr, u64 now_ms) {
    if (len == (ssize_t)sizeof(bt_meta_packet_t)) {
        const bt_meta_packet_t* m = (const bt_meta_packet_t*)raw;
        if (m->magic == BT_MAGIC_META &&
            m->checksum == bt_checksum((const uint8_t*)m, sizeof(*m) - 2)) {
            s_peer_ip_addr = src_addr;
            struct in_addr ia; ia.s_addr = src_addr;
            snprintf(g_bt_bridge.peer_ip_str, sizeof(g_bt_bridge.peer_ip_str), "%s", inet_ntoa(ia));

            g_bt_bridge.esp_bt_node_online = true;
            g_bt_bridge.phone_connected    = (m->connected != 0);
            g_bt_bridge.avrcp_playing      = (m->playing != 0);
            g_bt_bridge.a2dp_streaming     = ((m->flags & 0x01) != 0);
            g_bt_bridge.phone_volume_pct   = m->volume_pct;
            g_bt_bridge.progress_ms        = m->progress_ms;
            g_bt_bridge.duration_ms        = m->duration_ms;
            g_bt_bridge.last_ctrl_rx_ms    = now_ms;

            strncpy(g_bt_bridge.track_title, m->title, sizeof(g_bt_bridge.track_title) - 1);
            g_bt_bridge.track_title[sizeof(g_bt_bridge.track_title) - 1] = '\0';
            strncpy(g_bt_bridge.track_artist, m->artist, sizeof(g_bt_bridge.track_artist) - 1);
            g_bt_bridge.track_artist[sizeof(g_bt_bridge.track_artist) - 1] = '\0';
            strncpy(g_bt_bridge.track_album, m->album, sizeof(g_bt_bridge.track_album) - 1);
            g_bt_bridge.track_album[sizeof(g_bt_bridge.track_album) - 1] = '\0';
        }
    } else if (len == (ssize_t)sizeof(bt_call_packet_t)) {
        const bt_call_packet_t* c = (const bt_call_packet_t*)raw;
        if (c->magic == BT_MAGIC_CALL &&
            c->checksum == bt_checksum((const uint8_t*)c, sizeof(*c) - 2)) {
            s_peer_ip_addr = src_addr;
            g_bt_bridge.esp_bt_node_online     = true;
            g_bt_bridge.last_ctrl_rx_ms        = now_ms;
            g_bt_bridge.call_state             = (bt_call_state_t)(c->call_state <= BT_CALL_ACTIVE ? c->call_state : BT_CALL_IDLE);
            g_bt_bridge.esp_confirmed_mic_mode = (bt_mic_mode_t)(c->active_mic_mode < BT_MIC_COUNT ? c->active_mic_mode : BT_MIC_3DS);
            g_bt_bridge.mic_muted              = (c->muted != 0);
            g_bt_bridge.sco_audio_active       = (c->audio_connected != 0);
            g_bt_bridge.call_duration_sec      = c->call_duration_sec;

            if (c->caller_id[0] != '\0') {
                strncpy(g_bt_bridge.caller_id, c->caller_id, sizeof(g_bt_bridge.caller_id) - 1);
                g_bt_bridge.caller_id[sizeof(g_bt_bridge.caller_id) - 1] = '\0';
            }
            strncpy(g_bt_bridge.caller_name, c->caller_name, sizeof(g_bt_bridge.caller_name) - 1);
            g_bt_bridge.caller_name[sizeof(g_bt_bridge.caller_name) - 1] = '\0';
        }
    }
}

static void queue_decoded_pcm_to_chn3_locked(const bt_audio_packet_t* pkt, u64 now_ms) {
    if (!g_audio.is_initialized) return;

    bool is_call = ((pkt->flags & BT_AUDIO_FLAG_CALL_MONO) != 0);
    if (is_call && !g_bt_bridge.bt_calls_enabled) return;
    if (!is_call && !g_bt_bridge.bt_audio_enabled) return;
    if (is_call && g_bt_bridge.mic_mode == BT_MIC_PHONE_CTRL) return; // Mic C: Handed off to Phone

    uint8_t ch = is_call ? 1 : 2;
    uint16_t sr = pkt->sample_rate ? pkt->sample_rate : (is_call ? 8000 : 44100);
    ensure_ndsp_chn3_format(ch, sr);

    // Find next free waveBuf slot
    int slot = -1;
    for (int i = 0; i < BT_NDSP_SLOTS; i++) {
        int cand = (s_ndsp_slot_idx + i) % BT_NDSP_SLOTS;
        if (s_bt_wbuf[cand].status == NDSP_WBUF_FREE || s_bt_wbuf[cand].status == NDSP_WBUF_DONE) {
            slot = cand;
            s_ndsp_slot_idx = (cand + 1) % BT_NDSP_SLOTS;
            break;
        }
    }
    if (slot < 0 || !s_bt_pcm_buf[slot]) return;

    int16_t* dst = (int16_t*)s_bt_pcm_buf[slot];
    uint16_t plen = pkt->payload_len;
    if (plen > 512) plen = 512;

    uint32_t total_frames = 0;
    if (ch == 2) {
        ima_dec_state_t dl = { pkt->pred_l, (int8_t)(pkt->idx_l < 0 ? 0 : (pkt->idx_l > 88 ? 88 : pkt->idx_l)) };
        ima_dec_state_t dr = { pkt->pred_r, (int8_t)(pkt->idx_r < 0 ? 0 : (pkt->idx_r > 88 ? 88 : pkt->idx_r)) };
        for (uint16_t i = 0; i < plen; i++) {
            uint8_t b = pkt->data[i];
            dst[i * 2 + 0] = ima_decode_nibble(b & 0x0F, &dl);
            dst[i * 2 + 1] = ima_decode_nibble((b >> 4) & 0x0F, &dr);
        }
        total_frames = plen;
    } else {
        ima_dec_state_t dm = { pkt->pred_l, (int8_t)(pkt->idx_l < 0 ? 0 : (pkt->idx_l > 88 ? 88 : pkt->idx_l)) };
        int32_t abs_sum = 0;
        for (uint16_t i = 0; i < plen; i++) {
            uint8_t b = pkt->data[i];
            int16_t s0 = ima_decode_nibble(b & 0x0F, &dm);
            int16_t s1 = ima_decode_nibble((b >> 4) & 0x0F, &dm);
            dst[i * 2 + 0] = s0;
            dst[i * 2 + 1] = s1;
            abs_sum += abs((int)s0) + abs((int)s1);
        }
        total_frames = (uint32_t)plen * 2U;
        if (total_frames > 0) {
            s_rx_voice_rms = abs_sum / (int32_t)total_frames;
            s_last_rx_voice_ms = now_ms;
        }
    }

    if (total_frames == 0) return;

    memset(&s_bt_wbuf[slot], 0, sizeof(ndspWaveBuf));
    s_bt_wbuf[slot].data_vaddr = dst;
    s_bt_wbuf[slot].nsamples   = total_frames;
    DSP_FlushDataCache(dst, total_frames * ch * sizeof(int16_t));
    ndspChnWaveBufAdd(BT_NDSP_CHANNEL, &s_bt_wbuf[slot]);

    g_bt_bridge.last_audio_rx_ms = now_ms;
    g_bt_bridge.rx_audio_packets++;
}

static void pump_micu_uplink_locked(u64 now_ms) {
    bool need_3ds_mic = g_bt_bridge.bt_calls_enabled &&
                        (g_bt_bridge.call_state == BT_CALL_ACTIVE) &&
                        (g_bt_bridge.mic_mode == BT_MIC_3DS) &&
                        !g_bt_bridge.mic_muted;
    if (!need_3ds_mic) {
        stop_micu_capture_locked();
        return;
    }

    start_micu_capture_locked();
    if (!s_mic_hw_running || !s_mic_shared_mem || s_mic_data_size == 0) return;

    u32 write_off = micGetLastSampleOffset() & ~3U;
    if (write_off >= s_mic_data_size) return;

    int32_t avail_bytes = (int32_t)write_off - (int32_t)s_mic_read_offset;
    if (avail_bytes < 0) avail_bytes += (int32_t)s_mic_data_size;

    // Wait until we have at least ~30ms (256 samples = 512 PCM16 bytes)
    if (avail_bytes < 512) return;

    // Software half-duplex echo suppressor: duck lid mic 80% when far-end voice is coming out of speakers
    bool echo_duck = ((now_ms - s_last_rx_voice_ms) < 120 && s_rx_voice_rms > 1400);

    int chunks = 0;
    while (avail_bytes >= 512 && chunks < 3) {
        bt_mic_uplink_packet_t up;
        up.magic       = BT_MAGIC_MIC_TX;
        up.seq         = ++s_mic_seq;
        up.sample_rate = 8180;
        up.payload_len = 128; // 256 samples packed into 128 ADPCM bytes
        up.pred        = (int16_t)s_mic_enc.pred;
        up.idx         = s_mic_enc.idx;
        up.flags       = 1;

        for (int i = 0; i < 128; i++) {
            uint32_t o0 = s_mic_read_offset;
            uint32_t o1 = (s_mic_read_offset + 2) % s_mic_data_size;
            int16_t s0 = *(const int16_t*)(s_mic_shared_mem + o0);
            int16_t s1 = *(const int16_t*)(s_mic_shared_mem + o1);
            s_mic_read_offset = (s_mic_read_offset + 4) % s_mic_data_size;
            if (echo_duck) { s0 /= 5; s1 /= 5; }
            uint8_t n0 = ima_encode_sample(s0, &s_mic_enc);
            uint8_t n1 = ima_encode_sample(s1, &s_mic_enc);
            up.data[i] = (uint8_t)((n1 << 4) | (n0 & 0x0F));
        }
        memset(&up.data[128], 0, 128);
        up.checksum = bt_checksum((const uint8_t*)&up, sizeof(up) - 2);

        send_udp_to_bt_node(BT_UDP_MIC_TX_PORT, &up, sizeof(up));
        g_bt_bridge.tx_mic_packets++;
        avail_bytes -= 512;
        chunks++;
    }
}

void bt_bridge_update(void) {
    if (!g_bt_bridge.bt_audio_enabled && !g_bt_bridge.bt_calls_enabled) return;

    u64 now_ms = osGetTime();
    if (s_last_hello_ms == 0 || (now_ms - s_last_hello_ms) >= 3000) {
        s_last_hello_ms = now_ms;
        bt_bridge_send_cmd(BT_CMD_HELLO, (uint8_t)g_bt_bridge.mic_mode);
    }

    LightLock_Lock(&s_bt_lock);
    open_sockets_if_needed_locked();

    // 1. Drain control/meta/call packets on :35562
    if (s_udp_ctrl_fd >= 0) {
        uint8_t buf[256];
        for (int i = 0; i < 8; i++) {
            struct sockaddr_in src;
            socklen_t slen = sizeof(src);
            ssize_t n = recvfrom(s_udp_ctrl_fd, buf, sizeof(buf), 0, (struct sockaddr*)&src, &slen);
            if (n <= 0) break;
            process_ctrl_packet_locked(buf, n, src.sin_addr.s_addr, now_ms);
        }
    }

    if (g_bt_bridge.esp_bt_node_online && (now_ms - g_bt_bridge.last_ctrl_rx_ms) > 4000) {
        g_bt_bridge.esp_bt_node_online = false;
        g_bt_bridge.phone_connected = false;
        g_bt_bridge.a2dp_streaming = false;
        if (g_bt_bridge.call_state != BT_CALL_IDLE) {
            g_bt_bridge.call_state = BT_CALL_IDLE;
            stop_micu_capture_locked();
        }
    }

    // 2. Drain audio ADPCM packets on :35560 -> NDSP Ch 3
    if (s_udp_audio_fd >= 0) {
        bt_audio_packet_t pkt;
        for (int i = 0; i < 12; i++) {
            struct sockaddr_in src;
            socklen_t slen = sizeof(src);
            ssize_t n = recvfrom(s_udp_audio_fd, &pkt, sizeof(pkt), 0, (struct sockaddr*)&src, &slen);
            if (n != (ssize_t)sizeof(pkt)) {
                if (n <= 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
                if (n <= 0) break;
                continue;
            }
            if (pkt.magic == BT_MAGIC_AUDIO_RX &&
                pkt.checksum == bt_checksum((const uint8_t*)&pkt, sizeof(pkt) - 2)) {
                queue_decoded_pcm_to_chn3_locked(&pkt, now_ms);
            }
        }
    }

    // 3. Pause NDSP Ch 3 playback if phone switched to Mic C Phone Handoff
    if (g_audio.is_initialized && g_bt_bridge.call_state == BT_CALL_ACTIVE &&
        g_bt_bridge.mic_mode == BT_MIC_PHONE_CTRL) {
        ndspChnWaveBufClear(BT_NDSP_CHANNEL);
    }

    // 4. Sync Front-Left ducking gain with Jukebox/Synth alerts
    apply_ndsp_chn3_mix();

    // 5. Capture & stream 3DS lid mic uplink when Mic A is active in call
    pump_micu_uplink_locked(now_ms);

    update_bt_status_string();
    LightLock_Unlock(&s_bt_lock);
}

void bt_bridge_set_audio_enabled(bool enabled) {
    LightLock_Lock(&s_bt_lock);
    g_bt_bridge.bt_audio_enabled = enabled;
    if (enabled) open_sockets_if_needed_locked();
    else close_sockets_if_disabled_locked();
    update_bt_status_string();
    LightLock_Unlock(&s_bt_lock);
    if (enabled) bt_bridge_send_cmd(BT_CMD_HELLO, (uint8_t)g_bt_bridge.mic_mode);
}

void bt_bridge_toggle_audio_enabled(void) {
    bt_bridge_set_audio_enabled(!g_bt_bridge.bt_audio_enabled);
}

bool bt_bridge_is_audio_enabled(void) {
    return g_bt_bridge.bt_audio_enabled;
}

void bt_bridge_set_calls_enabled(bool enabled) {
    LightLock_Lock(&s_bt_lock);
    g_bt_bridge.bt_calls_enabled = enabled;
    if (enabled) open_sockets_if_needed_locked();
    else {
        stop_micu_capture_locked();
        g_bt_bridge.call_state = BT_CALL_IDLE;
        close_sockets_if_disabled_locked();
    }
    update_bt_status_string();
    LightLock_Unlock(&s_bt_lock);
    if (enabled) bt_bridge_send_cmd(BT_CMD_HELLO, (uint8_t)g_bt_bridge.mic_mode);
}

void bt_bridge_toggle_calls_enabled(void) {
    bt_bridge_set_calls_enabled(!g_bt_bridge.bt_calls_enabled);
}

bool bt_bridge_is_calls_enabled(void) {
    return g_bt_bridge.bt_calls_enabled;
}

void bt_bridge_set_mic_mode(bt_mic_mode_t mode) {
    if (mode >= BT_MIC_COUNT) mode = BT_MIC_3DS;
    LightLock_Lock(&s_bt_lock);
    g_bt_bridge.mic_mode = mode;
    if (mode != BT_MIC_3DS) {
        stop_micu_capture_locked();
    }
    if (mode == BT_MIC_PHONE_CTRL && g_audio.is_initialized) {
        ndspChnWaveBufClear(BT_NDSP_CHANNEL);
    }
    update_bt_status_string();
    LightLock_Unlock(&s_bt_lock);

    // Immediately push live mic mode change to ESP32 even mid-call!
    bt_bridge_send_cmd(BT_CMD_SET_MIC_MODE, (uint8_t)mode);
}

void bt_bridge_cycle_mic_mode(void) {
    bt_mic_mode_t next = (bt_mic_mode_t)(((int)g_bt_bridge.mic_mode + 1) % BT_MIC_COUNT);
    bt_bridge_set_mic_mode(next);
}

bt_mic_mode_t bt_bridge_get_mic_mode(void) {
    return g_bt_bridge.mic_mode;
}

const char* bt_bridge_get_mic_mode_name(bt_mic_mode_t mode) {
    if (mode >= 0 && mode < BT_MIC_COUNT) return s_mic_mode_names[mode];
    return s_mic_mode_names[0];
}

const char* bt_bridge_get_mic_short_label(bt_mic_mode_t mode) {
    if (mode >= 0 && mode < BT_MIC_COUNT) return s_mic_short_labels[mode];
    return s_mic_short_labels[0];
}

bool bt_bridge_send_cmd(bt_cmd_id_t cmd, uint8_t param) {
    if (!g_bt_bridge.bt_audio_enabled && !g_bt_bridge.bt_calls_enabled) return false;
    bt_cmd_packet_t pkt;
    pkt.magic    = BT_MAGIC_CMD;
    pkt.cmd      = (uint8_t)cmd;
    pkt.param    = param;
    pkt.seq      = ++s_cmd_seq;
    pkt.checksum = bt_checksum((const uint8_t*)&pkt, sizeof(pkt) - 2);
    return send_udp_to_bt_node(BT_UDP_CTRL_PORT, &pkt, sizeof(pkt));
}

void bt_bridge_play_pause(void) {
    bt_bridge_send_cmd(BT_CMD_PLAY_PAUSE, 0);
}

void bt_bridge_next_track(void) {
    bt_bridge_send_cmd(BT_CMD_NEXT, 0);
}

void bt_bridge_prev_track(void) {
    bt_bridge_send_cmd(BT_CMD_PREV, 0);
}

void bt_bridge_adjust_volume(float delta) {
    LightLock_Lock(&s_bt_lock);
    g_bt_bridge.bt_volume += delta;
    if (g_bt_bridge.bt_volume < 0.0f) g_bt_bridge.bt_volume = 0.0f;
    if (g_bt_bridge.bt_volume > 1.0f) g_bt_bridge.bt_volume = 1.0f;
    apply_ndsp_chn3_mix();
    LightLock_Unlock(&s_bt_lock);
    bt_bridge_send_cmd((delta >= 0.0f) ? BT_CMD_VOL_UP : BT_CMD_VOL_DOWN, 10);
}

void bt_bridge_answer_call(void) {
    if (!g_bt_bridge.bt_calls_enabled) return;
    bt_bridge_send_cmd(BT_CMD_ANSWER, 0);
}

void bt_bridge_decline_or_hangup(void) {
    if (!g_bt_bridge.bt_calls_enabled) return;
    bt_bridge_send_cmd(BT_CMD_DECLINE_HANGUP, 0);
}

void bt_bridge_redial(void) {
    if (!g_bt_bridge.bt_calls_enabled) return;
    bt_bridge_send_cmd(BT_CMD_REDIAL, 0);
}

void bt_bridge_toggle_mute(void) {
    if (!g_bt_bridge.bt_calls_enabled) return;
    LightLock_Lock(&s_bt_lock);
    g_bt_bridge.mic_muted = !g_bt_bridge.mic_muted;
    LightLock_Unlock(&s_bt_lock);
    bt_bridge_send_cmd(BT_CMD_MUTE_TOGGLE, g_bt_bridge.mic_muted ? 1 : 0);
}

void bt_bridge_clear_bonds(void) {
    bt_bridge_send_cmd(BT_CMD_CLEAR_BONDS, 0);
}

bool bt_bridge_is_audio_active(void) {
    if (!g_bt_bridge.bt_audio_enabled) return false;
    if (g_media_bridge.source_mode == MEDIA_SOURCE_SD_LOCAL ||
        g_media_bridge.source_mode == MEDIA_SOURCE_SPOTIFY) {
        return false;
    }
    return g_bt_bridge.esp_bt_node_online && g_bt_bridge.phone_connected;
}

bool bt_bridge_is_streaming(void) {
    if (!g_bt_bridge.bt_audio_enabled) return false;
    if (g_bt_bridge.a2dp_streaming) return true;
    return (g_bt_bridge.last_audio_rx_ms > 0 && (osGetTime() - g_bt_bridge.last_audio_rx_ms) < 500);
}

bool bt_bridge_is_ringing(void) {
    return g_bt_bridge.bt_calls_enabled && (g_bt_bridge.call_state == BT_CALL_INCOMING);
}

bool bt_bridge_is_in_call(void) {
    return g_bt_bridge.bt_calls_enabled &&
           (g_bt_bridge.call_state == BT_CALL_ACTIVE || g_bt_bridge.call_state == BT_CALL_DIALING);
}

void bt_bridge_sync_duck_mix(void) {
    LightLock_Lock(&s_bt_lock);
    apply_ndsp_chn3_mix();
    LightLock_Unlock(&s_bt_lock);
}
