#ifndef MEDIA_BRIDGE_H
#define MEDIA_BRIDGE_H

#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MEDIA_UDP_META_PORT   35556
#define MEDIA_UDP_CMD_PORT    35557
#define MEDIA_UDP_AUX_PORT    35558 // Pro V3.1: DTC ('VWDT') & Live Weather ('VWWX') packets
#define MEDIA_TCP_UPLOAD_PORT 8081  // Pro V3.0/V3.1: Music Drop & Path-Jailed SD Manager

typedef enum {
    MEDIA_SOURCE_AUTO = 0,     // Priority: BT Phone -> Spotify Remote -> SD Jukebox
    MEDIA_SOURCE_SPOTIFY = 1,  // Prefer Spotify Remote HUD
    MEDIA_SOURCE_SD_LOCAL = 2, // Force local SD Jukebox
    MEDIA_SOURCE_BT_PHONE = 3, // Prefer Bluetooth Phone A2DP / HFP
    MEDIA_SOURCE_COUNT = 4
} media_source_mode_t;

typedef enum {
    MEDIA_CMD_HELLO       = 0,
    MEDIA_CMD_PLAY_PAUSE  = 1,
    MEDIA_CMD_NEXT        = 2,
    MEDIA_CMD_PREV        = 3,
    MEDIA_CMD_VOL_UP      = 4,
    MEDIA_CMD_VOL_DOWN    = 5,
    MEDIA_CMD_DTC_SCAN      = 6, // Trigger OBD-II Mode 03 scan on ESP32
    MEDIA_CMD_DTC_CLEAR     = 7, // Trigger OBD-II Mode 04 clear (On-The-Go allowed)
    MEDIA_CMD_WEATHER_CFG   = 8, // Sync Live Weather enable flag (param=0/1)
    MEDIA_CMD_SEND_MAPS_PIN = 9  // Request ESP32 to push Google Maps pin to phone
} media_cmd_t;

typedef struct {
    bool     sta_connected;
    bool     active;
    bool     is_playing;
    uint8_t  volume_pct;
    uint32_t progress_ms;
    uint32_t duration_ms;
    char     title[64];
    char     artist[64];
    char     album[64];
    u64      last_rx_ms;
} spotify_remote_state_t;

typedef struct {
    // STRICT DEFAULTS: All Connected V3.0/V3.1 features OFF by default
    bool                music_receiver_enabled; // Option 1 & #10: Wireless SD Music/File Manager (:8081)
    bool                spotify_remote_enabled; // Option 2: Official Spotify Remote (:35556/:35557)
    bool                live_weather_enabled;   // #11: Live Open-Meteo Weather & Road-Freeze Fusion
    media_source_mode_t source_mode;

    spotify_remote_state_t spotify;

    // Live Streaming Upload Status
    bool     upload_in_progress;
    char     upload_filename[64];
    uint32_t upload_bytes_received;
    uint32_t upload_content_length;
    int      upload_progress_pct;
    uint32_t uploads_completed;

    char     status_str[64];
} media_bridge_state_t;

extern media_bridge_state_t g_media_bridge;

void media_bridge_init(void);
void media_bridge_cleanup(void);
void media_bridge_update(void); // Non-blocking; safe to run on Core 1 worker thread

// Option 1 & #10: Wireless DRM-Free Music Upload + Unified SD File Manager (OFF by default)
void media_bridge_set_music_receiver_enabled(bool enabled);
void media_bridge_toggle_music_receiver(void);
bool media_bridge_is_music_receiver_enabled(void);

// Option 2: Official Spotify Web API Remote HUD (OFF by default)
void media_bridge_set_spotify_remote_enabled(bool enabled);
void media_bridge_toggle_spotify_remote(void);
bool media_bridge_is_spotify_remote_enabled(void);

// #11: Live Weather & Road-Freeze Fusion (OFF by default)
void media_bridge_set_live_weather_enabled(bool enabled);
void media_bridge_toggle_live_weather(void);
bool media_bridge_is_live_weather_enabled(void);

// Source Routing, Commands & Parked Pin Sync
void media_bridge_cycle_source_mode(void);
void media_bridge_set_source_mode(media_source_mode_t mode);
const char* media_bridge_get_source_mode_name(void);
bool media_bridge_is_spotify_active(void);
bool media_bridge_send_cmd(media_cmd_t cmd, uint8_t param);
bool media_bridge_send_raw_cmd(media_cmd_t cmd, uint8_t param);
bool media_bridge_send_parked_pin(float lat, float lon);
bool media_bridge_send_maps_pin(float lat, float lon, uint8_t trip_cat, bool push_phone);

#ifdef __cplusplus
}
#endif

#endif // MEDIA_BRIDGE_H
