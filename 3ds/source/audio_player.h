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
} audio_track_t;

typedef struct {
    bool is_initialized;
    bool is_playing;
    bool is_paused;
    bool shuffle;
    bool repeat;

    int current_track_idx;
    int total_tracks;
    audio_track_t playlist[MAX_PLAYLIST_TRACKS];

    uint32_t current_time_sec;
    float volume; // 0.0f to 1.0f
} audio_player_state_t;

void audio_init(void);
void audio_cleanup(void);
void audio_update(void); // Call each frame

// Media Controls
void audio_play(void);
void audio_pause(void);
void audio_toggle(void);
void audio_next(void);
void audio_prev(void);
void audio_toggle_shuffle(void);
void audio_toggle_repeat(void);
void audio_set_volume(float vol);

extern audio_player_state_t g_audio;

#ifdef __cplusplus
}
#endif

#endif // AUDIO_PLAYER_H
