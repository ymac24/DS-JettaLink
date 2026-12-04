#ifndef AUDIO_PLAYER_H
#define AUDIO_PLAYER_H

#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MAX_PLAYLIST_TRACKS 128

typedef struct {
    char file_path[128];
    char title[64];
    char artist[64];
    char album[64];
    uint32_t duration_sec;
    bool is_wav_streamable;
} audio_track_t;

typedef struct {
    bool is_initialized;
    bool is_playing;
    bool is_paused;
    bool shuffle;
    bool repeat;
    bool wav_stream_active;

    int current_track_idx;
    int total_tracks;
    audio_track_t playlist[MAX_PLAYLIST_TRACKS];

    uint32_t current_time_sec;
    float volume; // 0.0f to 1.0f

    // Smart Audio Ducking for Nav, Camera & Safety Intercom
    bool  ducking_enabled;
    bool  driver_front_left_duck_only; // Duck Front-Left channel ONLY (LHD driver seat)
    bool  is_ducked;
    float current_duck_multiplier; // 0.2f (ducked) to 1.0f (full)
    float target_duck_multiplier;
} audio_player_state_t;

void audio_init(void);
void audio_cleanup(void);
void audio_update(void);        // Call each frame on Core 0
void audio_stream_refill(void); // Non-blocking double-buffer NDSP WAV refill (Core 1 worker)
void audio_rescan_sd_music(void);

// Media Controls (auto-routes to Spotify Remote when active, else local SD WAV player)
void audio_play(void);
void audio_pause(void);
void audio_toggle(void);
void audio_toggle_play_pause(void);
void audio_next(void);
void audio_next_track(void);
void audio_prev(void);
void audio_prev_track(void);
void audio_toggle_shuffle(void);
void audio_toggle_repeat(void);
void audio_set_volume(float vol);
void audio_adjust_volume(float delta);
audio_track_t* audio_get_current_track(void);

// Unified Now-Playing Display Helpers (Spotify Remote OR SD Jukebox)
const char* audio_get_display_title(void);
const char* audio_get_display_artist(void);
bool        audio_is_active_playing(void);
uint32_t    audio_get_display_progress_sec(void);
uint32_t    audio_get_display_duration_sec(void);

// Audio Ducking Controls
void audio_duck_start(void);
void audio_duck_release(void);
void audio_toggle_ducking(void);
void audio_toggle_ducking_enabled(void);
void audio_set_ducking_enabled(bool enabled);
bool audio_is_ducking_enabled(void);
void audio_set_driver_front_left_only(bool enabled);
bool audio_is_driver_front_left_only(void);

extern audio_player_state_t g_audio;

#ifdef __cplusplus
}
#endif

#endif // AUDIO_PLAYER_H
