#ifndef BT_BRIDGE_H
#define BT_BRIDGE_H

#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// =========================================================================
// v3.2_BLUETOOTH WIRE PROTOCOL (Matched Byte-for-Byte with Both ESP32 Firmwares)
// =========================================================================
#define BT_UDP_AUDIO_RX_PORT 35560 // ESP32 -> 3DS ('VWBA' ADPCM audio)
#define BT_UDP_MIC_TX_PORT   35561 // 3DS -> ESP32 ('VWBU' 3DS MICU uplink)
#define BT_UDP_CTRL_PORT     35562 // Bidirectional ('VWBM','VWBC','VWBT')

#define BT_MAGIC_AUDIO_RX    0x56574241UL // 'VWBA'
#define BT_MAGIC_MIC_TX      0x56574255UL // 'VWBU'
#define BT_MAGIC_META        0x5657424DUL // 'VWBM'
#define BT_MAGIC_CALL        0x56574243UL // 'VWBC'
#define BT_MAGIC_CMD         0x56574254UL // 'VWBT'

#define BT_AUDIO_FLAG_CALL_MONO 0x01
#define BT_NDSP_CHANNEL         3

typedef enum {
    BT_MIC_3DS = 0,        // Mic A: Nintendo 3DS Built-in Lid Mic (MICU @ 8.18 kHz + Echo Supp)
    BT_MIC_ESP32_I2S = 1,  // Mic B: External ESP32 INMP441 I2S MEMS Mic (GPIO26/25/33)
    BT_MIC_PHONE_CTRL = 2, // Mic C: Phone Mic/Speaker Handoff (3DS keeps Call HUD/Hangup/Switch)
    BT_MIC_COUNT = 3
} bt_mic_mode_t;

typedef enum {
    BT_CALL_IDLE = 0,
    BT_CALL_INCOMING = 1,
    BT_CALL_DIALING = 2,
    BT_CALL_ACTIVE = 3
} bt_call_state_t;

typedef enum {
    BT_CMD_HELLO = 0,
    BT_CMD_PLAY_PAUSE = 1,
    BT_CMD_NEXT = 2,
    BT_CMD_PREV = 3,
    BT_CMD_VOL_UP = 4,
    BT_CMD_VOL_DOWN = 5,
    BT_CMD_ANSWER = 6,
    BT_CMD_DECLINE_HANGUP = 7,
    BT_CMD_REDIAL = 8,
    BT_CMD_MUTE_TOGGLE = 9,
    BT_CMD_SET_MIC_MODE = 10,
    BT_CMD_CLEAR_BONDS = 11
} bt_cmd_id_t;

typedef struct {
    // STRICT DEFAULTS: Opt-in OFF until enabled by user
    bool            bt_audio_enabled;   // Classic A2DP phone music -> 3DS AUX out
    bool            bt_calls_enabled;   // HFP incoming/active calls + Caller ID
    bt_mic_mode_t   mic_mode;           // Switchable live mid-call (A=3DS, B=ESP-I2S, C=Phone)

    // ESP32 BT Node link status (works for both 2-Board Node & 1-Board Mode)
    bool            esp_bt_node_online;
    bool            phone_connected;
    bool            a2dp_streaming;
    bool            avrcp_playing;
    uint8_t         phone_volume_pct;
    uint32_t        progress_ms;
    uint32_t        duration_ms;
    char            track_title[64];
    char            track_artist[64];
    char            track_album[64];

    // Hands-Free Call State
    bt_call_state_t call_state;
    bt_mic_mode_t   esp_confirmed_mic_mode;
    bool            mic_muted;
    bool            sco_audio_active;
    uint16_t        call_duration_sec;
    char            caller_id[64];
    char            caller_name[64];

    // Stats & Telemetry
    u64             last_ctrl_rx_ms;
    u64             last_audio_rx_ms;
    uint32_t        rx_audio_packets;
    uint32_t        tx_mic_packets;
    float           bt_volume;          // 0.0f .. 1.0f NDSP Ch 3 gain
    char            peer_ip_str[32];
    char            status_str[64];
} bt_bridge_state_t;

extern bt_bridge_state_t g_bt_bridge;

void bt_bridge_init(void);
void bt_bridge_cleanup(void);
void bt_bridge_update(void); // Non-blocking; safe on Core 1 worker thread

// Strict opt-in toggles & persistence sync
void bt_bridge_set_audio_enabled(bool enabled);
void bt_bridge_toggle_audio_enabled(void);
bool bt_bridge_is_audio_enabled(void);

void bt_bridge_set_calls_enabled(bool enabled);
void bt_bridge_toggle_calls_enabled(void);
bool bt_bridge_is_calls_enabled(void);

// Live Mid-Call Microphone Switcher (Mic A: 3DS, Mic B: ESP-I2S, Mic C: Phone)
void bt_bridge_set_mic_mode(bt_mic_mode_t mode);
void bt_bridge_cycle_mic_mode(void); // Works seamlessly while idle OR live in an active call!
bt_mic_mode_t bt_bridge_get_mic_mode(void);
const char* bt_bridge_get_mic_mode_name(bt_mic_mode_t mode);
const char* bt_bridge_get_mic_short_label(bt_mic_mode_t mode);

// AVRCP Media & HFP Call Commands
bool bt_bridge_send_cmd(bt_cmd_id_t cmd, uint8_t param);
void bt_bridge_play_pause(void);
void bt_bridge_next_track(void);
void bt_bridge_prev_track(void);
void bt_bridge_adjust_volume(float delta);
void bt_bridge_answer_call(void);
void bt_bridge_decline_or_hangup(void);
void bt_bridge_redial(void);
void bt_bridge_toggle_mute(void);
void bt_bridge_clear_bonds(void);

// State Queries for UI, Audio Priority & Core 1 Worker Cadence
bool bt_bridge_is_audio_active(void);
bool bt_bridge_is_streaming(void);
bool bt_bridge_is_ringing(void);
bool bt_bridge_is_in_call(void);
void bt_bridge_sync_duck_mix(void);

#ifdef __cplusplus
}
#endif

#endif // BT_BRIDGE_H
