/*
 * 2013 VW Jetta SE 3DS Telemetry (v3.2_Bluetooth)
 * Board #2 Firmware: Dedicated Classic Bluetooth Audio & Hands-Free Co-Processor
 *
 * Target Hardware: AITRIP / Espressif ESP-WROOM-32 (Classic BT + 2.4 GHz Wi-Fi, 520 KB SRAM)
 * Role: Optional Dedicated 2nd ESP32 Node (Recommended Setup)
 *   - Connects over Wi-Fi STA to Board #1 ("VW_JETTA_CAN" / "volkswagen")
 *   - Pairs with your Smartphone as "VW Jetta 3DS BT" (A2DP Sink + AVRCP 1.6 + HFP Hands-Free)
 *   - Streams phone music (44.1 kHz Stereo IMA-ADPCM) & call voice (8 kHz Mono IMA-ADPCM)
 *     over UDP :35560 ('VWBA') to the Nintendo 3DS -> single 3DS 3.5mm AUX cord to Jetta stereo!
 *   - Supports LIVE mid-call switching between all 3 Microphone Modes ('VWBT' BT_CMD_SET_MIC_MODE):
 *       Mic A (0 = BT_MIC_3DS):        3DS lid mic uplink over UDP :35561 ('VWBU') -> HFP SCO
 *       Mic B (1 = BT_MIC_ESP32_I2S):  External INMP441 I2S MEMS mic (SCK=26, WS=25, SD=33) -> HFP SCO
 *       Mic C (2 = BT_MIC_PHONE_CTRL): Disconnects SCO audio back to Phone/Car while keeping 3DS HUD control
 *   - Optional Hardware DAC Mode: Set #define BT_USE_PCM5102A_DAC 1 to drive PCM5102A I2S DAC directly
 *
 * Note: If you only want to run ONE ESP32 board, set #define ENABLE_SINGLE_BOARD_BT 1
 * inside esp32_bridge/jetta_esp32_bridge.ino instead!
 */

#include <WiFi.h>
#include <WiFiUdp.h>
#include <WebServer.h>
#include <Preferences.h>
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_bt_device.h"
#include "esp_gap_bt_api.h"
#include "esp_a2dp_api.h"
#include "esp_avrc_api.h"
#include "esp_hf_client_api.h"
#include "driver/i2s.h"

// =========================================================================
// HARDWARE CONFIGURATION FLAGS
// =========================================================================
#define BT_DEVICE_NAME       "VW Jetta 3DS BT"
#define AP_STA_TARGET_SSID   "VW_JETTA_CAN"
#define AP_STA_TARGET_PASS   "volkswagen"

// Option 1C: Set to 1 if wiring a PCM5102A external I2S DAC directly to Board #2
// (BCK=GPIO26, WS=GPIO25, DOUT=GPIO22). Keep 0 for 3DS 3.5mm AUX output!
#define BT_USE_PCM5102A_DAC  0

// INMP441 External I2S Microphone Pinout (Mic B: BT_MIC_ESP32_I2S)
#define I2S_MIC_SCK_PIN      26
#define I2S_MIC_WS_PIN       25
#define I2S_MIC_SD_PIN       33
#define I2S_MIC_PORT         I2S_NUM_1

// Optional PCM5102A DAC Pinout (when BT_USE_PCM5102A_DAC == 1)
#define I2S_DAC_BCK_PIN      26
#define I2S_DAC_WS_PIN       25
#define I2S_DAC_DOUT_PIN     22
#define I2S_DAC_PORT         I2S_NUM_0

// =========================================================================
// WIRE PROTOCOL CONSTANTS (Matched Byte-for-Byte with 3DS bt_bridge.h)
// =========================================================================
static const uint16_t BT_UDP_AUDIO_RX_PORT = 35560; // ESP32 -> 3DS ('VWBA')
static const uint16_t BT_UDP_MIC_TX_PORT   = 35561; // 3DS -> ESP32 ('VWBU')
static const uint16_t BT_UDP_CTRL_PORT     = 35562; // Bidirectional ('VWBM','VWBC','VWBT')

static const uint32_t BT_MAGIC_AUDIO_RX = 0x56574241; // 'VWBA'
static const uint32_t BT_MAGIC_MIC_TX   = 0x56574255; // 'VWBU'
static const uint32_t BT_MAGIC_META     = 0x5657424D; // 'VWBM'
static const uint32_t BT_MAGIC_CALL     = 0x56574243; // 'VWBC'
static const uint32_t BT_MAGIC_CMD      = 0x56574254; // 'VWBT'

#define BT_AUDIO_FLAG_CALL_MONO 0x01

enum BtMicMode : uint8_t {
    BT_MIC_3DS        = 0, // Mic A: 3DS built-in lid mic
    BT_MIC_ESP32_I2S  = 1, // Mic B: External INMP441 I2S mic
    BT_MIC_PHONE_CTRL = 2  // Mic C: Phone speaker & mic handoff
};

enum BtCallState : uint8_t {
    BT_CALL_IDLE     = 0,
    BT_CALL_INCOMING = 1,
    BT_CALL_DIALING  = 2,
    BT_CALL_ACTIVE   = 3
};

enum BtCmdId : uint8_t {
    BT_CMD_HELLO          = 0,
    BT_CMD_PLAY_PAUSE     = 1,
    BT_CMD_NEXT           = 2,
    BT_CMD_PREV           = 3,
    BT_CMD_VOL_UP         = 4,
    BT_CMD_VOL_DOWN       = 5,
    BT_CMD_ANSWER         = 6,
    BT_CMD_DECLINE_HANGUP = 7,
    BT_CMD_REDIAL         = 8,
    BT_CMD_MUTE_TOGGLE    = 9,
    BT_CMD_SET_MIC_MODE   = 10,
    BT_CMD_CLEAR_BONDS    = 11
};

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
    uint8_t  flags;
    uint8_t  data[256];
    uint16_t checksum;
} bt_mic_uplink_packet_t;

typedef struct {
    uint32_t magic;       // 0x5657424D ('VWBM')
    uint8_t  connected;
    uint8_t  playing;
    uint8_t  volume_pct;
    uint8_t  flags;       // bit 0: streaming audio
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
    uint8_t  call_state;        // BtCallState
    uint8_t  active_mic_mode;   // BtMicMode
    uint8_t  muted;
    uint8_t  audio_connected;   // 1 when HFP SCO is active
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

// =========================================================================
// IMA-ADPCM TABLES & HELPERS (Matched with 3DS bt_bridge.c)
// =========================================================================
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
} ima_state_t;

static inline uint8_t ima_encode_sample(int16_t sample, ima_state_t* st) {
    int32_t step = s_ima_step_table[st->idx];
    int32_t diff = (int32_t)sample - st->pred;
    uint8_t nibble = 0;
    if (diff < 0) {
        nibble = 8;
        diff = -diff;
    }
    int32_t delta = step >> 3;
    if (diff >= step) { nibble |= 4; diff -= step; delta += step; }
    if (diff >= (step >> 1)) { nibble |= 2; diff -= (step >> 1); delta += (step >> 1); }
    if (diff >= (step >> 2)) { nibble |= 1; delta += (step >> 2); }

    if (nibble & 8) st->pred -= delta;
    else st->pred += delta;
    if (st->pred > 32767) st->pred = 32767;
    if (st->pred < -32768) st->pred = -32768;

    int next_idx = st->idx + s_ima_index_table[nibble];
    if (next_idx < 0) next_idx = 0;
    if (next_idx > 88) next_idx = 88;
    st->idx = (int8_t)next_idx;
    return nibble & 0x0F;
}

static inline int16_t ima_decode_nibble(uint8_t nibble, ima_state_t* st) {
    int32_t step = s_ima_step_table[st->idx];
    int32_t delta = step >> 3;
    if (nibble & 4) delta += step;
    if (nibble & 2) delta += (step >> 1);
    if (nibble & 1) delta += (step >> 2);
    if (nibble & 8) st->pred -= delta;
    else st->pred += delta;
    if (st->pred > 32767) st->pred = 32767;
    if (st->pred < -32768) st->pred = -32768;

    int next_idx = st->idx + s_ima_index_table[nibble & 0x0F];
    if (next_idx < 0) next_idx = 0;
    if (next_idx > 88) next_idx = 88;
    st->idx = (int8_t)next_idx;
    return (int16_t)st->pred;
}

static uint16_t computeChecksum(const uint8_t* data, size_t len) {
    uint32_t sum = 0;
    for (size_t i = 0; i < len; i++) sum += data[i];
    return (uint16_t)(sum & 0xFFFF);
}

// =========================================================================
// RUNTIME STATE & RING BUFFERS
// =========================================================================
WiFiUDP udpAudioTx;
WiFiUDP udpMicRx;
WiFiUDP udpCtrl;
WebServer webServer(80);
Preferences btPrefs;

static IPAddress s_3ds_target_ip(255, 255, 255, 255);
static bool      s_3ds_ip_learned = false;

static volatile bool     s_a2dp_connected   = false;
static volatile bool     s_a2dp_streaming   = false;
static volatile bool     s_avrc_playing     = false;
static volatile uint8_t  s_bt_volume_pct    = 80;
static volatile uint32_t s_avrc_pos_ms      = 0;
static volatile uint32_t s_avrc_dur_ms      = 0;
static volatile uint8_t  s_call_state       = BT_CALL_IDLE;
static volatile uint8_t  s_mic_mode         = BT_MIC_3DS;
static volatile bool     s_mic_muted        = false;
static volatile bool     s_hfp_connected    = false;
static volatile bool     s_hfp_audio_up     = false;
static volatile uint32_t s_call_start_ms    = 0;

static char s_track_title[64]  = "Not Connected";
static char s_track_artist[64] = "Pair VW Jetta 3DS BT";
static char s_track_album[64]  = "";
static char s_caller_id[64]    = "Unknown Caller";
static char s_caller_name[64]  = "";

static esp_bd_addr_t s_hfp_peer_bda = {0};
static bool          s_has_hfp_bda  = false;
static esp_bd_addr_t s_a2dp_peer_bda = {0};
static bool          s_has_a2dp_bda = false;

static ima_state_t s_a2dp_enc_l = {0, 0};
static ima_state_t s_a2dp_enc_r = {0, 0};
static ima_state_t s_sco_enc    = {0, 0};
static uint16_t    s_audio_seq  = 0;
static uint16_t    s_meta_seq   = 0;
static uint16_t    s_call_seq   = 0;
static uint8_t     s_avrc_tl    = 0;

// Lock-free PCM Ring Buffer for HFP Outgoing SCO Mic Audio (8 kHz 16-bit mono)
#define SCO_MIC_RING_SAMPLES 4096
static int16_t           s_sco_mic_ring[SCO_MIC_RING_SAMPLES];
static volatile uint32_t s_sco_mic_wr = 0;
static volatile uint32_t s_sco_mic_rd = 0;
static portMUX_TYPE      s_mic_mux    = portMUX_INITIALIZER_UNLOCKED;

static bool s_i2s_mic_installed = false;
#if BT_USE_PCM5102A_DAC
static bool s_i2s_dac_installed = false;
#endif

static void pushScoMicSample(int16_t s) {
    portENTER_CRITICAL(&s_mic_mux);
    uint32_t next = (s_sco_mic_wr + 1) % SCO_MIC_RING_SAMPLES;
    if (next == s_sco_mic_rd) {
        s_sco_mic_rd = (s_sco_mic_rd + 1) % SCO_MIC_RING_SAMPLES;
    }
    s_sco_mic_ring[s_sco_mic_wr] = s;
    s_sco_mic_wr = next;
    portEXIT_CRITICAL(&s_mic_mux);
}

static void clearScoMicRing() {
    portENTER_CRITICAL(&s_mic_mux);
    s_sco_mic_wr = 0;
    s_sco_mic_rd = 0;
    portEXIT_CRITICAL(&s_mic_mux);
}

// =========================================================================
// I2S HARDWARE MANAGEMENT (Mic B: INMP441 & Optional DAC: PCM5102A)
// =========================================================================
static void stopI2sMic() {
    if (!s_i2s_mic_installed) return;
    i2s_driver_uninstall(I2S_MIC_PORT);
    s_i2s_mic_installed = false;
}

static void startI2sMic() {
#if BT_USE_PCM5102A_DAC
    // If PCM5102A DAC uses GPIO26/25 on I2S_NUM_0, do not double-bind pins
    return;
#endif
    if (s_i2s_mic_installed) return;
    i2s_config_t cfg = {};
    cfg.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX);
    cfg.sample_rate = 8000;
    cfg.bits_per_sample = I2S_BITS_PER_SAMPLE_32BIT;
    cfg.channel_format = I2S_CHANNEL_FMT_ONLY_LEFT;
    cfg.communication_format = I2S_COMM_FORMAT_STAND_I2S;
    cfg.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;
    cfg.dma_buf_count = 4;
    cfg.dma_buf_len = 128;
    cfg.use_apll = false;

    i2s_pin_config_t pins = {};
    pins.bck_io_num = I2S_MIC_SCK_PIN;
    pins.ws_io_num = I2S_MIC_WS_PIN;
    pins.data_out_num = I2S_PIN_NO_CHANGE;
    pins.data_in_num = I2S_MIC_SD_PIN;

    if (i2s_driver_install(I2S_MIC_PORT, &cfg, 0, NULL) == ESP_OK) {
        i2s_set_pin(I2S_MIC_PORT, &pins);
        i2s_zero_dma_buffer(I2S_MIC_PORT);
        s_i2s_mic_installed = true;
    }
}

#if BT_USE_PCM5102A_DAC
static void ensureI2sDac(uint32_t sample_rate) {
    if (!s_i2s_dac_installed) {
        i2s_config_t cfg = {};
        cfg.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX);
        cfg.sample_rate = sample_rate;
        cfg.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
        cfg.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
        cfg.communication_format = I2S_COMM_FORMAT_STAND_I2S;
        cfg.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;
        cfg.dma_buf_count = 6;
        cfg.dma_buf_len = 256;
        cfg.use_apll = false;

        i2s_pin_config_t pins = {};
        pins.bck_io_num = I2S_DAC_BCK_PIN;
        pins.ws_io_num = I2S_DAC_WS_PIN;
        pins.data_out_num = I2S_DAC_DOUT_PIN;
        pins.data_in_num = I2S_PIN_NO_CHANGE;

        if (i2s_driver_install(I2S_DAC_PORT, &cfg, 0, NULL) == ESP_OK) {
            i2s_set_pin(I2S_DAC_PORT, &pins);
            s_i2s_dac_installed = true;
        }
    } else {
        i2s_set_sample_rates(I2S_DAC_PORT, sample_rate);
    }
}
#endif

// =========================================================================
// AUDIO UDP STREAMING TO 3DS (:35560)
// =========================================================================
static void sendStereoAdpcmTo3ds(const int16_t* pcm, uint32_t frame_count) {
    if (WiFi.status() != WL_CONNECTED || !pcm || frame_count == 0) return;

    uint32_t idx = 0;
    while (idx < frame_count) {
        uint32_t chunk = frame_count - idx;
        if (chunk > 512) chunk = 512;

        bt_audio_packet_t pkt;
        pkt.magic       = BT_MAGIC_AUDIO_RX;
        pkt.seq         = ++s_audio_seq;
        pkt.flags       = 0; // Stereo 44.1 kHz music
        pkt.channels    = 2;
        pkt.sample_rate = 44100;
        pkt.payload_len = (uint16_t)chunk;
        pkt.pred_l      = (int16_t)s_a2dp_enc_l.pred;
        pkt.idx_l       = s_a2dp_enc_l.idx;
        pkt.pred_r      = (int16_t)s_a2dp_enc_r.pred;
        pkt.idx_r       = s_a2dp_enc_r.idx;

        for (uint32_t i = 0; i < chunk; i++) {
            int16_t l = pcm[(idx + i) * 2 + 0];
            int16_t r = pcm[(idx + i) * 2 + 1];
            uint8_t nl = ima_encode_sample(l, &s_a2dp_enc_l);
            uint8_t nr = ima_encode_sample(r, &s_a2dp_enc_r);
            pkt.data[i] = (uint8_t)((nr << 4) | (nl & 0x0F));
        }
        if (chunk < 512) memset(&pkt.data[chunk], 0, 512 - chunk);
        pkt.checksum = computeChecksum((const uint8_t*)&pkt, sizeof(pkt) - 2);

        udpAudioTx.beginPacket(s_3ds_target_ip, BT_UDP_AUDIO_RX_PORT);
        udpAudioTx.write((const uint8_t*)&pkt, sizeof(pkt));
        udpAudioTx.endPacket();

        idx += chunk;
    }
}

static void sendCallMonoAdpcmTo3ds(const int16_t* pcm, uint32_t sample_count) {
    if (WiFi.status() != WL_CONNECTED || !pcm || sample_count == 0) return;
    if (s_mic_mode == BT_MIC_PHONE_CTRL) return; // Handed off to phone

    uint32_t idx = 0;
    while (idx < sample_count) {
        uint32_t chunk = sample_count - idx;
        if (chunk > 512) chunk = 512;
        uint32_t pairs = (chunk + 1) / 2;

        bt_audio_packet_t pkt;
        pkt.magic       = BT_MAGIC_AUDIO_RX;
        pkt.seq         = ++s_audio_seq;
        pkt.flags       = BT_AUDIO_FLAG_CALL_MONO;
        pkt.channels    = 1;
        pkt.sample_rate = 8000;
        pkt.payload_len = (uint16_t)pairs;
        pkt.pred_l      = (int16_t)s_sco_enc.pred;
        pkt.idx_l       = s_sco_enc.idx;
        pkt.pred_r      = 0;
        pkt.idx_r       = 0;

        for (uint32_t i = 0; i < pairs; i++) {
            int16_t s0 = pcm[idx + i * 2];
            int16_t s1 = (idx + i * 2 + 1 < sample_count) ? pcm[idx + i * 2 + 1] : s0;
            uint8_t n0 = ima_encode_sample(s0, &s_sco_enc);
            uint8_t n1 = ima_encode_sample(s1, &s_sco_enc);
            pkt.data[i] = (uint8_t)((n1 << 4) | (n0 & 0x0F));
        }
        if (pairs < 512) memset(&pkt.data[pairs], 0, 512 - pairs);
        pkt.checksum = computeChecksum((const uint8_t*)&pkt, sizeof(pkt) - 2);

        udpAudioTx.beginPacket(s_3ds_target_ip, BT_UDP_AUDIO_RX_PORT);
        udpAudioTx.write((const uint8_t*)&pkt, sizeof(pkt));
        udpAudioTx.endPacket();

        idx += chunk;
    }
}

// =========================================================================
// LIVE MID-CALL MICROPHONE SWITCHER (Mic A / B / C)
// =========================================================================
static void applyMicModeLive(uint8_t mode) {
    if (mode > BT_MIC_PHONE_CTRL) mode = BT_MIC_3DS;
    s_mic_mode = mode;
    btPrefs.putUChar("mic_mode", mode);
    clearScoMicRing();

    if (mode == BT_MIC_3DS) {
        // Mic A: 3DS lid mic uplink (:35561). Ensure ESP32 I2S mic is stopped and SCO connected.
        stopI2sMic();
        if (s_hfp_connected && s_has_hfp_bda && !s_hfp_audio_up && s_call_state != BT_CALL_IDLE) {
            esp_hf_client_connect_audio(s_hfp_peer_bda);
        }
    } else if (mode == BT_MIC_ESP32_I2S) {
        // Mic B: External INMP441 I2S mic on GPIO26/25/33. Ensure SCO connected.
        startI2sMic();
        if (s_hfp_connected && s_has_hfp_bda && !s_hfp_audio_up && s_call_state != BT_CALL_IDLE) {
            esp_hf_client_connect_audio(s_hfp_peer_bda);
        }
    } else if (mode == BT_MIC_PHONE_CTRL) {
        // Mic C: Disconnect HFP SCO audio so phone/car factory mic+speaker handles voice
        // while keeping HFP control & 3DS call overlay alive for Hang Up / switching back.
        stopI2sMic();
        if (s_hfp_connected && s_has_hfp_bda && s_hfp_audio_up) {
            esp_hf_client_disconnect_audio(s_hfp_peer_bda);
        }
    }
}

// =========================================================================
// BLUETOOTH STACK CALLBACKS (A2DP + AVRCP + HFP)
// =========================================================================
static void a2dpDataCallback(const uint8_t* data, uint32_t len) {
    if (!data || len < 4) return;
    // Pause music forwarding during active voice call so HFP SCO owns NDSP Ch 3
    if (s_call_state == BT_CALL_ACTIVE && s_hfp_audio_up) return;

#if BT_USE_PCM5102A_DAC
    ensureI2sDac(44100);
    size_t written = 0;
    i2s_write(I2S_DAC_PORT, data, len, &written, 0);
#else
    sendStereoAdpcmTo3ds((const int16_t*)data, len / 4);
#endif
}

static void a2dpEventCallback(esp_a2d_cb_event_t event, esp_a2d_cb_param_t* param) {
    if (event == ESP_A2D_CONNECTION_STATE_EVT) {
        s_a2dp_connected = (param->conn_stat.state == ESP_A2D_CONNECTION_STATE_CONNECTED);
        if (s_a2dp_connected) {
            memcpy(s_a2dp_peer_bda, param->conn_stat.remote_bda, sizeof(esp_bd_addr_t));
            s_has_a2dp_bda = true;
            snprintf(s_track_title, sizeof(s_track_title), "Phone Connected");
            snprintf(s_track_artist, sizeof(s_track_artist), "Start Music on Phone");
        } else {
            s_a2dp_streaming = false;
            s_avrc_playing = false;
            s_has_a2dp_bda = false;
            snprintf(s_track_title, sizeof(s_track_title), "Not Connected");
            snprintf(s_track_artist, sizeof(s_track_artist), "Pair VW Jetta 3DS BT");
        }
    } else if (event == ESP_A2D_AUDIO_STATE_EVT) {
        s_a2dp_streaming = (param->audio_stat.state == ESP_A2D_AUDIO_STATE_STARTED);
        s_avrc_playing = s_a2dp_streaming;
        if (s_a2dp_streaming) {
            s_a2dp_enc_l = {0, 0};
            s_a2dp_enc_r = {0, 0};
        }
    }
}

static void requestAvrcMetadata() {
    uint8_t attr_mask = ESP_AVRC_MD_ATTR_TITLE | ESP_AVRC_MD_ATTR_ARTIST | ESP_AVRC_MD_ATTR_ALBUM;
    s_avrc_tl = (s_avrc_tl + 1) & 0x0F;
    esp_avrc_ct_send_metadata_cmd(s_avrc_tl, attr_mask);
}

static void avrcEventCallback(esp_avrc_ct_cb_event_t event, esp_avrc_ct_cb_param_t* param) {
    if (event == ESP_AVRC_CT_CONNECTION_STATE_EVT) {
        if (param->conn_stat.connected) {
            esp_avrc_ct_send_register_notification_cmd((++s_avrc_tl) & 0x0F, ESP_AVRC_RN_TRACK_CHANGE, 0);
            esp_avrc_ct_send_register_notification_cmd((++s_avrc_tl) & 0x0F, ESP_AVRC_RN_PLAY_STATUS_CHANGE, 0);
            requestAvrcMetadata();
        }
    } else if (event == ESP_AVRC_CT_METADATA_RSP_EVT) {
        uint8_t* txt = param->meta_rsp.attr_text;
        int len = param->meta_rsp.attr_length;
        if (txt && len > 0) {
            if (len > 63) len = 63;
            if (param->meta_rsp.attr_id == ESP_AVRC_MD_ATTR_TITLE) {
                memcpy(s_track_title, txt, len);
                s_track_title[len] = '\0';
            } else if (param->meta_rsp.attr_id == ESP_AVRC_MD_ATTR_ARTIST) {
                memcpy(s_track_artist, txt, len);
                s_track_artist[len] = '\0';
            } else if (param->meta_rsp.attr_id == ESP_AVRC_MD_ATTR_ALBUM) {
                memcpy(s_track_album, txt, len);
                s_track_album[len] = '\0';
            }
        }
    } else if (event == ESP_AVRC_CT_CHANGE_NOTIFY_EVT) {
        if (param->change_ntf.event_id == ESP_AVRC_RN_TRACK_CHANGE) {
            esp_avrc_ct_send_register_notification_cmd((++s_avrc_tl) & 0x0F, ESP_AVRC_RN_TRACK_CHANGE, 0);
            requestAvrcMetadata();
        } else if (param->change_ntf.event_id == ESP_AVRC_RN_PLAY_STATUS_CHANGE) {
            s_avrc_playing = (param->change_ntf.event_parameter.playback == ESP_AVRC_PLAYBACK_PLAYING);
            esp_avrc_ct_send_register_notification_cmd((++s_avrc_tl) & 0x0F, ESP_AVRC_RN_PLAY_STATUS_CHANGE, 0);
        }
    }
}

static void sendAvrcPassthrough(uint8_t key_code) {
    uint8_t tl1 = (++s_avrc_tl) & 0x0F;
    esp_avrc_ct_send_passthrough_cmd(tl1, key_code, ESP_AVRC_PT_CMD_STATE_PRESSED);
    uint8_t tl2 = (++s_avrc_tl) & 0x0F;
    esp_avrc_ct_send_passthrough_cmd(tl2, key_code, ESP_AVRC_PT_CMD_STATE_RELEASED);
}

static void hfpIncomingDataCb(const uint8_t* buf, uint32_t len) {
    if (!buf || len < 2) return;
#if BT_USE_PCM5102A_DAC
    // Mono to stereo duplication for optional DAC
    int16_t stereo[256];
    uint32_t samples = len / 2;
    const int16_t* in = (const int16_t*)buf;
    ensureI2sDac(8000);
    for (uint32_t i = 0; i < samples && i < 128; i++) {
        stereo[i * 2] = stereo[i * 2 + 1] = in[i];
    }
    size_t written = 0;
    i2s_write(I2S_DAC_PORT, stereo, (samples < 128 ? samples : 128) * 4, &written, 0);
#else
    sendCallMonoAdpcmTo3ds((const int16_t*)buf, len / 2);
#endif
}

static uint32_t hfpOutgoingDataCb(uint8_t* buf, uint32_t len) {
    if (!buf || len == 0) return 0;
    uint32_t want_samples = len / 2;
    int16_t* out = (int16_t*)buf;

    if (s_mic_muted || s_mic_mode == BT_MIC_PHONE_CTRL || s_call_state != BT_CALL_ACTIVE) {
        memset(buf, 0, len);
        return len;
    }

    portENTER_CRITICAL(&s_mic_mux);
    for (uint32_t i = 0; i < want_samples; i++) {
        if (s_sco_mic_rd != s_sco_mic_wr) {
            out[i] = s_sco_mic_ring[s_sco_mic_rd];
            s_sco_mic_rd = (s_sco_mic_rd + 1) % SCO_MIC_RING_SAMPLES;
        } else {
            out[i] = 0;
        }
    }
    portEXIT_CRITICAL(&s_mic_mux);
    return len;
}

static void hfpEventCallback(esp_hf_client_cb_event_t event, esp_hf_client_cb_param_t* param) {
    if (event == ESP_HF_CLIENT_CONNECTION_STATE_EVT) {
        s_hfp_connected = (param->conn_stat.state == ESP_HF_CLIENT_CONNECTION_STATE_SLC_CONNECTED ||
                           param->conn_stat.state == ESP_HF_CLIENT_CONNECTION_STATE_CONNECTED);
        if (s_hfp_connected) {
            memcpy(s_hfp_peer_bda, param->conn_stat.remote_bda, sizeof(esp_bd_addr_t));
            s_has_hfp_bda = true;
        } else {
            s_has_hfp_bda = false;
            s_hfp_audio_up = false;
            s_call_state = BT_CALL_IDLE;
            stopI2sMic();
        }
    } else if (event == ESP_HF_CLIENT_AUDIO_STATE_EVT) {
        bool up = (param->audio_stat.state == ESP_HF_CLIENT_AUDIO_STATE_CONNECTED ||
                   param->audio_stat.state == ESP_HF_CLIENT_AUDIO_STATE_CONNECTED_MSBC);
        s_hfp_audio_up = up;
        s_sco_enc = {0, 0};
        clearScoMicRing();
        if (up && s_mic_mode == BT_MIC_ESP32_I2S) startI2sMic();
        if (!up) stopI2sMic();
    } else if (event == ESP_HF_CLIENT_CIND_CALL_EVT) {
        if (param->call.status == ESP_HF_CALL_STATUS_CALL_IN_PROGRESS) {
            s_call_state = BT_CALL_ACTIVE;
            s_call_start_ms = millis();
            applyMicModeLive(s_mic_mode);
        } else {
            s_call_state = BT_CALL_IDLE;
            s_mic_muted = false;
            stopI2sMic();
            clearScoMicRing();
            snprintf(s_caller_id, sizeof(s_caller_id), "Unknown Caller");
            s_caller_name[0] = '\0';
        }
    } else if (event == ESP_HF_CLIENT_CIND_CALL_SETUP_EVT) {
        if (param->call_setup.status == ESP_HF_CALL_SETUP_STATUS_INCOMING) {
            s_call_state = BT_CALL_INCOMING;
        } else if (param->call_setup.status == ESP_HF_CALL_SETUP_STATUS_OUTGOING_DIALING ||
                   param->call_setup.status == ESP_HF_CALL_SETUP_STATUS_OUTGOING_ALERTING) {
            s_call_state = BT_CALL_DIALING;
        } else if (s_call_state != BT_CALL_ACTIVE) {
            s_call_state = BT_CALL_IDLE;
        }
    } else if (event == ESP_HF_CLIENT_CLIP_EVT && param->clip.number) {
        strncpy(s_caller_id, param->clip.number, sizeof(s_caller_id) - 1);
        s_caller_id[sizeof(s_caller_id) - 1] = '\0';
    }
}

static void clearAllBluetoothBonds() {
    int count = esp_bt_gap_get_bond_device_num();
    if (count > 0) {
        esp_bd_addr_t* list = (esp_bd_addr_t*)malloc(count * sizeof(esp_bd_addr_t));
        if (list) {
            if (esp_bt_gap_get_bond_device_list(&count, list) == ESP_OK) {
                for (int i = 0; i < count; i++) {
                    esp_bt_gap_remove_bond_device(list[i]);
                }
            }
            free(list);
        }
    }
}

static void initClassicBluetoothStack() {
    btStart();
    esp_bluedroid_init();
    esp_bluedroid_enable();
    esp_bt_dev_set_device_name(BT_DEVICE_NAME);

    esp_avrc_ct_init();
    esp_avrc_ct_register_callback(avrcEventCallback);

    esp_a2d_register_callback(a2dpEventCallback);
    esp_a2d_sink_register_data_callback(a2dpDataCallback);
    esp_a2d_sink_init();

    esp_hf_client_register_callback(hfpEventCallback);
    esp_hf_client_register_data_callback(hfpIncomingDataCb, hfpOutgoingDataCb);
    esp_hf_client_init();

    esp_bt_io_cap_t iocap = ESP_BT_IO_CAP_NONE;
    esp_bt_gap_set_security_param(ESP_BT_SP_IOCAP_MODE, &iocap, sizeof(iocap));
    esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
}

// =========================================================================
// WEB PORTAL (/bt & /) ON BOARD #2
// =========================================================================
static const char* getMicModeLabel(uint8_t m) {
    if (m == BT_MIC_ESP32_I2S)  return "Mic B: ESP32 INMP441 I2S";
    if (m == BT_MIC_PHONE_CTRL) return "Mic C: Phone Handoff";
    return "Mic A: 3DS Built-in Lid Mic";
}

static void handleBtStatusPage() {
    String html = "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
                  "<title>VW Jetta 3DS BT Node</title>"
                  "<style>body{font-family:sans-serif;background:#0d1320;color:#eef;padding:18px;max-width:560px;margin:auto}"
                  ".card{background:#162033;padding:14px;border-radius:8px;margin-bottom:14px}"
                  "button{padding:12px 16px;background:#c03030;color:#fff;border:0;border-radius:6px;font-weight:bold;cursor:pointer}</style></head><body>"
                  "<h2>VW Jetta 3DS — Dedicated BT Node (Board #2)</h2>"
                  "<div class='card'>"
                  "<b>BT Device Name:</b> " BT_DEVICE_NAME "<br>"
                  "<b>Wi-Fi STA to Board #1:</b> " + (WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : String("Connecting...")) + "<br>"
                  "<b>3DS Audio Target IP:</b> " + s_3ds_target_ip.toString() + "<br>"
                  "<b>A2DP Music:</b> " + String(s_a2dp_connected ? "Connected" : "Waiting") + " (" + String(s_track_title) + ")<br>"
                  "<b>HFP Calls:</b> " + String(s_hfp_connected ? "Connected" : "Waiting") + "<br>"
                  "<b>Active Mic Mode:</b> " + String(getMicModeLabel(s_mic_mode)) + "<br>"
                  "<b>Audio Path:</b> " + String(BT_USE_PCM5102A_DAC ? "PCM5102A Hardware I2S DAC" : "3DS 3.5mm AUX Cord (:35560 ADPCM)") + "</div>"
                  "<form method='POST' action='/bt/clear'><button type='submit'>Clear Saved Bluetooth Pairings</button></form>"
                  "</body></html>";
    webServer.send(200, "text/html", html);
}

static void handleBtClearPost() {
    clearAllBluetoothBonds();
    webServer.sendHeader("Location", "/bt");
    webServer.send(303, "text/plain", "");
}

// =========================================================================
// COMMAND HANDLER & STATUS BROADCAST LOOP
// =========================================================================
static void dispatchCommandPacket(const bt_cmd_packet_t& cmd) {
    switch (cmd.cmd) {
        case BT_CMD_PLAY_PAUSE:
            sendAvrcPassthrough(s_avrc_playing ? ESP_AVRC_PT_CMD_PAUSE : ESP_AVRC_PT_CMD_PLAY);
            break;
        case BT_CMD_NEXT:
            sendAvrcPassthrough(ESP_AVRC_PT_CMD_FORWARD);
            break;
        case BT_CMD_PREV:
            sendAvrcPassthrough(ESP_AVRC_PT_CMD_BACKWARD);
            break;
        case BT_CMD_VOL_UP:
            if (s_bt_volume_pct <= 90) s_bt_volume_pct += 10;
            else s_bt_volume_pct = 100;
            if (s_hfp_connected) esp_hf_client_volume_update(ESP_HF_VOLUME_CONTROL_TARGET_SPK, (s_bt_volume_pct * 15) / 100);
            break;
        case BT_CMD_VOL_DOWN:
            if (s_bt_volume_pct >= 10) s_bt_volume_pct -= 10;
            else s_bt_volume_pct = 0;
            if (s_hfp_connected) esp_hf_client_volume_update(ESP_HF_VOLUME_CONTROL_TARGET_SPK, (s_bt_volume_pct * 15) / 100);
            break;
        case BT_CMD_ANSWER:
            if (s_hfp_connected) esp_hf_client_answer_call();
            break;
        case BT_CMD_DECLINE_HANGUP:
            if (s_hfp_connected) esp_hf_client_reject_call();
            break;
        case BT_CMD_REDIAL:
            if (s_hfp_connected) esp_hf_client_redial();
            break;
        case BT_CMD_MUTE_TOGGLE:
            s_mic_muted = !s_mic_muted;
            if (s_hfp_connected) esp_hf_client_volume_update(ESP_HF_VOLUME_CONTROL_TARGET_MIC, s_mic_muted ? 0 : 12);
            break;
        case BT_CMD_SET_MIC_MODE:
            applyMicModeLive(cmd.param);
            break;
        case BT_CMD_CLEAR_BONDS:
            clearAllBluetoothBonds();
            break;
        default:
            break;
    }
}

static void pollInboundUdp() {
    // 1. Control Commands from 3DS (:35562)
    int clen = udpCtrl.parsePacket();
    if (clen == (int)sizeof(bt_cmd_packet_t)) {
        bt_cmd_packet_t pkt;
        if (udpCtrl.read((uint8_t*)&pkt, sizeof(pkt)) == (int)sizeof(pkt)) {
            if (pkt.magic == BT_MAGIC_CMD &&
                pkt.checksum == computeChecksum((const uint8_t*)&pkt, sizeof(pkt) - 2)) {
                IPAddress src = udpCtrl.remoteIP();
                if (src[0] != 0) {
                    s_3ds_target_ip = src;
                    s_3ds_ip_learned = true;
                }
                if (pkt.cmd != BT_CMD_HELLO) {
                    dispatchCommandPacket(pkt);
                }
            }
        }
    }

    // 2. 3DS Lid Mic ADPCM Uplink (:35561) when Mic A (BT_MIC_3DS) is active
    int mlen = udpMicRx.parsePacket();
    while (mlen > 0) {
        if (mlen == (int)sizeof(bt_mic_uplink_packet_t)) {
            bt_mic_uplink_packet_t up;
            if (udpMicRx.read((uint8_t*)&up, sizeof(up)) == (int)sizeof(up)) {
                if (up.magic == BT_MAGIC_MIC_TX &&
                    up.checksum == computeChecksum((const uint8_t*)&up, sizeof(up) - 2) &&
                    s_mic_mode == BT_MIC_3DS && !s_mic_muted && s_call_state == BT_CALL_ACTIVE) {
                    ima_state_t dec = { up.pred, up.idx };
                    uint16_t bytes = up.payload_len;
                    if (bytes > 256) bytes = 256;
                    for (uint16_t i = 0; i < bytes; i++) {
                        uint8_t b = up.data[i];
                        pushScoMicSample(ima_decode_nibble(b & 0x0F, &dec));
                        pushScoMicSample(ima_decode_nibble((b >> 4) & 0x0F, &dec));
                    }
                }
            }
        } else {
            udpMicRx.flush();
        }
        mlen = udpMicRx.parsePacket();
    }

    // 3. External INMP441 I2S Mic Reader (Mic B: BT_MIC_ESP32_I2S)
    if (s_mic_mode == BT_MIC_ESP32_I2S && s_i2s_mic_installed && !s_mic_muted && s_call_state == BT_CALL_ACTIVE) {
        int32_t raw[64];
        size_t bytes_read = 0;
        if (i2s_read(I2S_MIC_PORT, raw, sizeof(raw), &bytes_read, 0) == ESP_OK && bytes_read > 0) {
            uint32_t cnt = bytes_read / 4;
            for (uint32_t i = 0; i < cnt; i++) {
                // INMP441 delivers 24-bit signed audio MSB-aligned in 32-bit word
                int16_t s16 = (int16_t)(raw[i] >> 14);
                pushScoMicSample(s16);
            }
        }
    }
}

static void broadcastStatusTo3ds() {
    if (WiFi.status() != WL_CONNECTED) return;

    bt_meta_packet_t meta;
    memset(&meta, 0, sizeof(meta));
    meta.magic       = BT_MAGIC_META;
    meta.connected   = s_a2dp_connected ? 1 : 0;
    meta.playing     = (s_avrc_playing || s_a2dp_streaming) ? 1 : 0;
    meta.volume_pct  = s_bt_volume_pct;
    meta.flags       = s_a2dp_streaming ? 1 : 0;
    meta.seq         = ++s_meta_seq;
    meta.progress_ms = s_avrc_pos_ms;
    meta.duration_ms = s_avrc_dur_ms;
    strncpy(meta.title, s_track_title, sizeof(meta.title) - 1);
    strncpy(meta.artist, s_track_artist, sizeof(meta.artist) - 1);
    strncpy(meta.album, s_track_album, sizeof(meta.album) - 1);
    meta.checksum    = computeChecksum((const uint8_t*)&meta, sizeof(meta) - 2);

    udpCtrl.beginPacket(s_3ds_target_ip, BT_UDP_CTRL_PORT);
    udpCtrl.write((const uint8_t*)&meta, sizeof(meta));
    udpCtrl.endPacket();

    bt_call_packet_t callPkt;
    memset(&callPkt, 0, sizeof(callPkt));
    callPkt.magic             = BT_MAGIC_CALL;
    callPkt.call_state        = s_call_state;
    callPkt.active_mic_mode   = s_mic_mode;
    callPkt.muted             = s_mic_muted ? 1 : 0;
    callPkt.audio_connected   = s_hfp_audio_up ? 1 : 0;
    callPkt.call_duration_sec = (s_call_state == BT_CALL_ACTIVE) ? (uint16_t)((millis() - s_call_start_ms) / 1000UL) : 0;
    callPkt.seq               = ++s_call_seq;
    strncpy(callPkt.caller_id, s_caller_id, sizeof(callPkt.caller_id) - 1);
    strncpy(callPkt.caller_name, s_caller_name, sizeof(callPkt.caller_name) - 1);
    callPkt.checksum          = computeChecksum((const uint8_t*)&callPkt, sizeof(callPkt) - 2);

    udpCtrl.beginPacket(s_3ds_target_ip, BT_UDP_CTRL_PORT);
    udpCtrl.write((const uint8_t*)&callPkt, sizeof(callPkt));
    udpCtrl.endPacket();
}

void setup() {
    Serial.begin(115200);
    btPrefs.begin("jetta_bt2", false);
    s_mic_mode = btPrefs.getUChar("mic_mode", BT_MIC_3DS);
    if (s_mic_mode > BT_MIC_PHONE_CTRL) s_mic_mode = BT_MIC_3DS;

    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(AP_STA_TARGET_SSID, AP_STA_TARGET_PASS);

    udpAudioTx.begin(BT_UDP_AUDIO_RX_PORT);
    udpMicRx.begin(BT_UDP_MIC_TX_PORT);
    udpCtrl.begin(BT_UDP_CTRL_PORT);

    webServer.on("/", HTTP_GET, handleBtStatusPage);
    webServer.on("/bt", HTTP_GET, handleBtStatusPage);
    webServer.on("/bt/clear", HTTP_POST, handleBtClearPost);
    webServer.begin();

    initClassicBluetoothStack();
    Serial.println("[INIT] Dedicated Board #2 BT Node (A2DP + AVRCP + HFP) Ready.");
}

void loop() {
    static uint32_t s_last_status_ms = 0;
    static uint32_t s_last_wifi_chk  = 0;

    webServer.handleClient();
    pollInboundUdp();

    uint32_t now = millis();
    if (WiFi.status() != WL_CONNECTED && (now - s_last_wifi_chk) >= 5000) {
        s_last_wifi_chk = now;
        WiFi.reconnect();
    }

    uint32_t interval = (s_call_state != BT_CALL_IDLE) ? 100 : 250;
    if ((now - s_last_status_ms) >= interval) {
        s_last_status_ms = now;
        broadcastStatusTo3ds();
    }

    delay(2);
}
