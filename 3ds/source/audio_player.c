#include "audio_player.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <dirent.h>
#include <sys/stat.h>

audio_player_state_t g_audio;

void audio_init(void) {
    memset(&g_audio, 0, sizeof(g_audio));
    g_audio.volume = 0.85f;
    g_audio.shuffle = false;
    g_audio.repeat = true;

    // Initialize 3DS DSP Audio hardware
    Result rc = ndspInit();
    if (R_SUCCEEDED(rc)) {
        g_audio.is_initialized = true;
        ndspSetOutputMode(NDSP_OUTPUT_STEREO);
        ndspChnReset(0);
        ndspChnSetInterp(0, NDSP_INTERP_POLYPHASE);
        ndspChnSetRate(0, 44100.0f);
        ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
    }

    mkdir("sdmc:/music", 0777);

    // Scan `sdmc:/music` for audio files
    DIR* dir = opendir("sdmc:/music");
    if (dir) {
        struct dirent* ent;
        while ((ent = readdir(dir)) != NULL && g_audio.total_tracks < MAX_PLAYLIST_TRACKS) {
            char* ext = strrchr(ent->d_name, '.');
            if (ext && (strcasecmp(ext, ".mp3") == 0 || strcasecmp(ext, ".wav") == 0 ||
                        strcasecmp(ext, ".flac") == 0 || strcasecmp(ext, ".ogg") == 0)) {
                audio_track_t* trk = &g_audio.playlist[g_audio.total_tracks];
                snprintf(trk->file_path, sizeof(trk->file_path), "sdmc:/music/%s", ent->d_name);
                // Strip extension for title
                strncpy(trk->title, ent->d_name, sizeof(trk->title) - 1);
                char* dot = strrchr(trk->title, '.');
                if (dot) *dot = '\0';
                strncpy(trk->artist, "SD Jukebox", sizeof(trk->artist) - 1);
                strncpy(trk->album, "In-Car Playlist", sizeof(trk->album) - 1);
                trk->duration_sec = 210; // Default estimate
                g_audio.total_tracks++;
            }
        }
        closedir(dir);
    }

    // Fallback sample tracks if SD card music folder is empty
    if (g_audio.total_tracks == 0) {
        audio_track_t* t1 = &g_audio.playlist[0];
        strncpy(t1->title, "Midnight City", sizeof(t1->title));
        strncpy(t1->artist, "M83", sizeof(t1->artist));
        strncpy(t1->album, "Hurry Up, We're Dreaming", sizeof(t1->album));
        t1->duration_sec = 243;

        audio_track_t* t2 = &g_audio.playlist[1];
        strncpy(t2->title, "Nightcall", sizeof(t2->title));
        strncpy(t2->artist, "Kavinsky", sizeof(t2->artist));
        strncpy(t2->album, "OutRun", sizeof(t2->album));
        t2->duration_sec = 259;

        audio_track_t* t3 = &g_audio.playlist[2];
        strncpy(t3->title, "Blinding Lights", sizeof(t3->title));
        strncpy(t3->artist, "The Weeknd", sizeof(t3->artist));
        strncpy(t3->album, "After Hours", sizeof(t3->album));
        t3->duration_sec = 200;

        g_audio.total_tracks = 3;
    }

    g_audio.current_track_idx = 0;
    g_audio.ducking_enabled = true;
    g_audio.driver_front_left_duck_only = true; // LHD Jetta driver seat focus
    g_audio.is_ducked = false;
    g_audio.current_duck_multiplier = 1.0f;
    g_audio.target_duck_multiplier = 1.0f;
}

void audio_cleanup(void) {
    if (g_audio.is_initialized) {
        ndspChnReset(0);
        ndspExit();
        g_audio.is_initialized = false;
    }
}

void audio_play(void) {
    g_audio.is_playing = true;
    g_audio.is_paused = false;
}

void audio_pause(void) {
    g_audio.is_playing = false;
    g_audio.is_paused = true;
}

void audio_toggle(void) {
    if (g_audio.is_playing) audio_pause();
    else audio_play();
}

void audio_toggle_play_pause(void) {
    audio_toggle();
}

void audio_next(void) {
    if (g_audio.total_tracks == 0) return;
    if (g_audio.shuffle) {
        g_audio.current_track_idx = rand() % g_audio.total_tracks;
    } else {
        g_audio.current_track_idx = (g_audio.current_track_idx + 1) % g_audio.total_tracks;
    }
    g_audio.current_time_sec = 0;
    audio_play();
}

void audio_next_track(void) {
    audio_next();
}

void audio_prev(void) {
    if (g_audio.total_tracks == 0) return;
    if (g_audio.current_time_sec > 3) {
        g_audio.current_time_sec = 0; // Restart track
    } else {
        g_audio.current_track_idx = (g_audio.current_track_idx - 1 + g_audio.total_tracks) % g_audio.total_tracks;
        g_audio.current_time_sec = 0;
    }
    audio_play();
}

void audio_prev_track(void) {
    audio_prev();
}

audio_track_t* audio_get_current_track(void) {
    if (g_audio.total_tracks <= 0) return NULL;
    int idx = g_audio.current_track_idx;
    if (idx < 0 || idx >= g_audio.total_tracks) idx = 0;
    return &g_audio.playlist[idx];
}

void audio_toggle_shuffle(void) {
    g_audio.shuffle = !g_audio.shuffle;
}

void audio_toggle_repeat(void) {
    g_audio.repeat = !g_audio.repeat;
}

static void audio_apply_channel_mix(void) {
    if (!g_audio.is_initialized) return;
    float mix[12] = { 0 };
    mix[0] = g_audio.volume * g_audio.current_duck_multiplier; // Front Left (Driver)
    mix[1] = g_audio.driver_front_left_duck_only ?
             g_audio.volume : (g_audio.volume * g_audio.current_duck_multiplier); // Front Right (Passenger)
    ndspChnSetMix(0, mix);
}

void audio_set_volume(float vol) {
    if (vol < 0.0f) vol = 0.0f;
    if (vol > 1.0f) vol = 1.0f;
    g_audio.volume = vol;
    audio_apply_channel_mix();
}

void audio_adjust_volume(float delta) {
    audio_set_volume(g_audio.volume + delta);
}

void audio_duck_start(void) {
    if (!g_audio.ducking_enabled) return;
    g_audio.is_ducked = true;
    g_audio.target_duck_multiplier = 0.25f; // Attenuate to 25% for voice/chime clarity
}

void audio_duck_release(void) {
    g_audio.is_ducked = false;
    g_audio.target_duck_multiplier = 1.0f; // Smoothly return to 100%
}

void audio_toggle_ducking(void) {
    g_audio.ducking_enabled = !g_audio.ducking_enabled;
    if (!g_audio.ducking_enabled) {
        g_audio.target_duck_multiplier = 1.0f;
    }
}

void audio_toggle_ducking_enabled(void) {
    audio_toggle_ducking();
}

void audio_set_ducking_enabled(bool enabled) {
    g_audio.ducking_enabled = enabled;
    if (!enabled) {
        g_audio.target_duck_multiplier = 1.0f;
    }
}

bool audio_is_ducking_enabled(void) {
    return g_audio.ducking_enabled;
}

void audio_set_driver_front_left_only(bool enabled) {
    g_audio.driver_front_left_duck_only = enabled;
    audio_apply_channel_mix();
}

bool audio_is_driver_front_left_only(void) {
    return g_audio.driver_front_left_duck_only;
}

void audio_update(void) {
    // Smoothly interpolate duck multiplier towards target
    if (fabsf(g_audio.current_duck_multiplier - g_audio.target_duck_multiplier) > 0.01f) {
        float step = (g_audio.target_duck_multiplier < g_audio.current_duck_multiplier) ? 0.12f : 0.05f;
        g_audio.current_duck_multiplier += (g_audio.target_duck_multiplier - g_audio.current_duck_multiplier) * step;
        audio_apply_channel_mix();
    }

    if (!g_audio.is_playing) return;

    static uint32_t last_tick = 0;
    uint32_t now = osGetTime();
    if (now - last_tick >= 1000) {
        last_tick = now;
        g_audio.current_time_sec++;

        audio_track_t* trk = &g_audio.playlist[g_audio.current_track_idx];
        if (g_audio.current_time_sec >= trk->duration_sec) {
            audio_next();
        }
    }
}
