#include "audio_player.h"
#include "media_bridge.h"
#include "bt_bridge.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <dirent.h>
#include <sys/stat.h>

#define AUDIO_STREAM_BUF_BYTES 32768

audio_player_state_t g_audio;

static LightLock   s_audio_lock;
static ndspWaveBuf s_music_wbuf[2];
static uint8_t*    s_music_pcm_buf[2] = { NULL, NULL };
static FILE*       s_wav_file = NULL;
static uint32_t    s_wav_data_offset = 0;
static uint32_t    s_wav_data_size = 0;
static uint32_t    s_wav_bytes_read = 0;
static uint32_t    s_wav_sample_rate = 44100;
static uint16_t    s_wav_channels = 2;
static uint16_t    s_wav_bits = 16;
static bool        s_wav_eof_reached = false;

static uint16_t read_u16_le(const uint8_t* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t read_u32_le(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool parse_wav_header(FILE* f, uint32_t* out_sr, uint16_t* out_ch,
                             uint16_t* out_bits, uint32_t* out_data_off, uint32_t* out_data_sz) {
    if (!f) return false;
    uint8_t riff[12];
    fseek(f, 0, SEEK_SET);
    if (fread(riff, 1, 12, f) != 12) return false;
    if (memcmp(riff, "RIFF", 4) != 0 || memcmp(riff + 8, "WAVE", 4) != 0) return false;

    bool got_fmt = false;
    uint16_t audio_fmt = 0, ch = 2, bits = 16;
    uint32_t sr = 44100;

    while (!feof(f)) {
        uint8_t chdr[8];
        if (fread(chdr, 1, 8, f) != 8) break;
        uint32_t csize = read_u32_le(chdr + 4);
        if (memcmp(chdr, "fmt ", 4) == 0 && csize >= 16) {
            uint8_t fbuf[16];
            if (fread(fbuf, 1, 16, f) != 16) return false;
            audio_fmt = read_u16_le(fbuf + 0);
            ch        = read_u16_le(fbuf + 2);
            sr        = read_u32_le(fbuf + 4);
            bits      = read_u16_le(fbuf + 14);
            if (csize > 16) fseek(f, (long)(csize - 16), SEEK_CUR);
            got_fmt = (audio_fmt == 1 && bits == 16 && (ch == 1 || ch == 2) && sr >= 8000 && sr <= 48000);
        } else if (memcmp(chdr, "data", 4) == 0) {
            if (!got_fmt) return false;
            long pos = ftell(f);
            if (pos < 0) return false;
            if (out_sr) *out_sr = sr;
            if (out_ch) *out_ch = ch;
            if (out_bits) *out_bits = bits;
            if (out_data_off) *out_data_off = (uint32_t)pos;
            if (out_data_sz) *out_data_sz = csize;
            return true;
        } else {
            fseek(f, (long)(csize + (csize & 1U)), SEEK_CUR);
        }
    }
    return false;
}

static void audio_apply_channel_mix_locked(void) {
    if (!g_audio.is_initialized) return;
    float mix[12] = { 0 };
    mix[0] = g_audio.volume * g_audio.current_duck_multiplier; // Front Left (Driver)
    mix[1] = g_audio.driver_front_left_duck_only ?
             g_audio.volume : (g_audio.volume * g_audio.current_duck_multiplier); // Front Right (Passenger)
    ndspChnSetMix(0, mix);
}

static void close_wav_stream_locked(void) {
    if (g_audio.is_initialized) {
        ndspChnWaveBufClear(0);
    }
    if (s_wav_file) {
        fclose(s_wav_file);
        s_wav_file = NULL;
    }
    g_audio.wav_stream_active = false;
    s_wav_bytes_read = 0;
    s_wav_data_size = 0;
    s_wav_eof_reached = false;
    s_music_wbuf[0].status = NDSP_WBUF_FREE;
    s_music_wbuf[1].status = NDSP_WBUF_FREE;
}

static void queue_wav_buf_locked(int idx) {
    if (!s_wav_file || !s_music_pcm_buf[idx] || !g_audio.is_initialized) return;
    if (s_wav_bytes_read >= s_wav_data_size) {
        s_wav_eof_reached = true;
        return;
    }

    uint32_t remaining = s_wav_data_size - s_wav_bytes_read;
    uint32_t frame_bytes = (uint32_t)s_wav_channels * (uint32_t)(s_wav_bits / 8);
    if (frame_bytes == 0) frame_bytes = 4;

    uint32_t to_read = (remaining < AUDIO_STREAM_BUF_BYTES) ? remaining : AUDIO_STREAM_BUF_BYTES;
    to_read -= (to_read % frame_bytes);
    if (to_read == 0) {
        s_wav_eof_reached = true;
        return;
    }

    size_t rd = fread(s_music_pcm_buf[idx], 1, to_read, s_wav_file);
    rd -= (rd % frame_bytes);
    if (rd == 0) {
        s_wav_eof_reached = true;
        return;
    }

    s_wav_bytes_read += (uint32_t)rd;
    DSP_FlushDataCache(s_music_pcm_buf[idx], (u32)rd);

    memset(&s_music_wbuf[idx], 0, sizeof(ndspWaveBuf));
    s_music_wbuf[idx].data_vaddr = s_music_pcm_buf[idx];
    s_music_wbuf[idx].nsamples   = (u32)(rd / frame_bytes);
    s_music_wbuf[idx].looping    = false;
    ndspChnWaveBufAdd(0, &s_music_wbuf[idx]);
}

static void open_current_track_wav_locked(void) {
    close_wav_stream_locked();
    if (!g_audio.is_initialized || g_audio.total_tracks <= 0) return;

    int idx = g_audio.current_track_idx;
    if (idx < 0 || idx >= g_audio.total_tracks) idx = 0;
    audio_track_t* trk = &g_audio.playlist[idx];
    if (trk->file_path[0] == '\0' || !trk->is_wav_streamable) return;

    FILE* f = fopen(trk->file_path, "rb");
    if (!f) return;

    uint32_t sr = 44100, d_off = 0, d_sz = 0;
    uint16_t ch = 2, bits = 16;
    if (!parse_wav_header(f, &sr, &ch, &bits, &d_off, &d_sz)) {
        fclose(f);
        return;
    }

    fseek(f, (long)d_off, SEEK_SET);
    s_wav_file        = f;
    s_wav_sample_rate = sr;
    s_wav_channels    = ch;
    s_wav_bits        = bits;
    s_wav_data_offset = d_off;
    s_wav_data_size   = d_sz;
    s_wav_bytes_read  = 0;
    s_wav_eof_reached = false;

    ndspChnReset(0);
    ndspChnSetInterp(0, NDSP_INTERP_POLYPHASE);
    ndspChnSetRate(0, (float)s_wav_sample_rate);
    ndspChnSetFormat(0, (s_wav_channels == 1) ? NDSP_FORMAT_MONO_PCM16 : NDSP_FORMAT_STEREO_PCM16);
    ndspChnSetPaused(0, false);
    audio_apply_channel_mix_locked();

    g_audio.wav_stream_active = true;
    queue_wav_buf_locked(0);
    queue_wav_buf_locked(1);
}

void audio_rescan_sd_music(void) {
    LightLock_Lock(&s_audio_lock);

    char prev_path[128] = "";
    if (g_audio.total_tracks > 0 && g_audio.current_track_idx >= 0 &&
        g_audio.current_track_idx < g_audio.total_tracks) {
        strncpy(prev_path, g_audio.playlist[g_audio.current_track_idx].file_path, sizeof(prev_path) - 1);
    }

    g_audio.total_tracks = 0;
    mkdir("sdmc:/music", 0777);

    DIR* dir = opendir("sdmc:/music");
    if (dir) {
        struct dirent* ent;
        while ((ent = readdir(dir)) != NULL && g_audio.total_tracks < MAX_PLAYLIST_TRACKS) {
            char* ext = strrchr(ent->d_name, '.');
            if (ext && (strcasecmp(ext, ".wav") == 0 || strcasecmp(ext, ".mp3") == 0 ||
                        strcasecmp(ext, ".flac") == 0 || strcasecmp(ext, ".ogg") == 0)) {
                audio_track_t* trk = &g_audio.playlist[g_audio.total_tracks];
                memset(trk, 0, sizeof(*trk));
                snprintf(trk->file_path, sizeof(trk->file_path), "sdmc:/music/%s", ent->d_name);
                strncpy(trk->title, ent->d_name, sizeof(trk->title) - 1);
                char* dot = strrchr(trk->title, '.');
                if (dot) *dot = '\0';
                strncpy(trk->artist, "SD Jukebox", sizeof(trk->artist) - 1);
                strncpy(trk->album, "In-Car Playlist", sizeof(trk->album) - 1);
                trk->duration_sec = 210;
                trk->is_wav_streamable = (strcasecmp(ext, ".wav") == 0);

                if (trk->is_wav_streamable) {
                    FILE* wf = fopen(trk->file_path, "rb");
                    if (wf) {
                        uint32_t sr = 44100, doff = 0, dsz = 0;
                        uint16_t ch = 2, bits = 16;
                        if (parse_wav_header(wf, &sr, &ch, &bits, &doff, &dsz) && sr > 0 && ch > 0) {
                            uint32_t bps = sr * (uint32_t)ch * (uint32_t)(bits / 8);
                            if (bps > 0) {
                                uint32_t secs = dsz / bps;
                                trk->duration_sec = (secs > 0) ? secs : 1;
                            }
                        }
                        fclose(wf);
                    }
                }
                g_audio.total_tracks++;
            }
        }
        closedir(dir);
    }

    if (g_audio.total_tracks == 0) {
        audio_track_t* t1 = &g_audio.playlist[0];
        memset(t1, 0, sizeof(*t1));
        strncpy(t1->title, "Midnight City", sizeof(t1->title) - 1);
        strncpy(t1->artist, "M83 (Sample)", sizeof(t1->artist) - 1);
        strncpy(t1->album, "Drop DRM-free WAV in /music", sizeof(t1->album) - 1);
        t1->duration_sec = 243;

        audio_track_t* t2 = &g_audio.playlist[1];
        memset(t2, 0, sizeof(*t2));
        strncpy(t2->title, "Nightcall", sizeof(t2->title) - 1);
        strncpy(t2->artist, "Kavinsky (Sample)", sizeof(t2->artist) - 1);
        strncpy(t2->album, "Drop DRM-free WAV in /music", sizeof(t2->album) - 1);
        t2->duration_sec = 259;

        audio_track_t* t3 = &g_audio.playlist[2];
        memset(t3, 0, sizeof(*t3));
        strncpy(t3->title, "Blinding Lights", sizeof(t3->title) - 1);
        strncpy(t3->artist, "The Weeknd (Sample)", sizeof(t3->artist) - 1);
        strncpy(t3->album, "Drop DRM-free WAV in /music", sizeof(t3->album) - 1);
        t3->duration_sec = 200;

        g_audio.total_tracks = 3;
    }

    int restored_idx = 0;
    if (prev_path[0] != '\0') {
        for (int i = 0; i < g_audio.total_tracks; i++) {
            if (strcmp(g_audio.playlist[i].file_path, prev_path) == 0) {
                restored_idx = i;
                break;
            }
        }
    }
    g_audio.current_track_idx = restored_idx;
    LightLock_Unlock(&s_audio_lock);
}

void audio_init(void) {
    LightLock_Init(&s_audio_lock);
    memset(&g_audio, 0, sizeof(g_audio));
    memset(s_music_wbuf, 0, sizeof(s_music_wbuf));
    g_audio.volume = 0.85f;
    g_audio.shuffle = false;
    g_audio.repeat = true;

    Result rc = ndspInit();
    if (R_SUCCEEDED(rc)) {
        g_audio.is_initialized = true;
        ndspSetOutputMode(NDSP_OUTPUT_STEREO);
        ndspChnReset(0);
        ndspChnSetInterp(0, NDSP_INTERP_POLYPHASE);
        ndspChnSetRate(0, 44100.0f);
        ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
        s_music_pcm_buf[0] = (uint8_t*)linearAlloc(AUDIO_STREAM_BUF_BYTES);
        s_music_pcm_buf[1] = (uint8_t*)linearAlloc(AUDIO_STREAM_BUF_BYTES);
    }

    audio_rescan_sd_music();

    g_audio.current_track_idx = 0;
    g_audio.ducking_enabled = true;
    g_audio.driver_front_left_duck_only = true; // LHD Jetta driver seat focus
    g_audio.is_ducked = false;
    g_audio.current_duck_multiplier = 1.0f;
    g_audio.target_duck_multiplier = 1.0f;
}

void audio_cleanup(void) {
    LightLock_Lock(&s_audio_lock);
    close_wav_stream_locked();
    for (int i = 0; i < 2; i++) {
        if (s_music_pcm_buf[i]) {
            linearFree(s_music_pcm_buf[i]);
            s_music_pcm_buf[i] = NULL;
        }
    }
    if (g_audio.is_initialized) {
        ndspChnReset(0);
        ndspExit();
        g_audio.is_initialized = false;
    }
    LightLock_Unlock(&s_audio_lock);
}

void audio_play(void) {
    LightLock_Lock(&s_audio_lock);
    g_audio.is_playing = true;
    g_audio.is_paused = false;
    if (g_audio.is_initialized) {
        if (s_wav_file) {
            ndspChnSetPaused(0, false);
        } else {
            open_current_track_wav_locked();
        }
    }
    LightLock_Unlock(&s_audio_lock);
}

void audio_pause(void) {
    LightLock_Lock(&s_audio_lock);
    g_audio.is_playing = false;
    g_audio.is_paused = true;
    if (g_audio.is_initialized && s_wav_file) {
        ndspChnSetPaused(0, true);
    }
    LightLock_Unlock(&s_audio_lock);
}

void audio_toggle(void) {
    if (bt_bridge_is_audio_active()) {
        if (g_audio.is_playing) audio_pause();
        bt_bridge_play_pause();
        return;
    }
    if (media_bridge_is_spotify_active()) {
        if (g_audio.is_playing) audio_pause(); // Keep local SD muted while Spotify controls phone
        media_bridge_send_cmd(MEDIA_CMD_PLAY_PAUSE, 0);
        return;
    }
    if (g_audio.is_playing) audio_pause();
    else audio_play();
}

void audio_toggle_play_pause(void) {
    audio_toggle();
}

void audio_next(void) {
    if (bt_bridge_is_audio_active()) {
        bt_bridge_next_track();
        return;
    }
    if (media_bridge_is_spotify_active()) {
        media_bridge_send_cmd(MEDIA_CMD_NEXT, 0);
        return;
    }
    if (g_audio.total_tracks == 0) return;
    LightLock_Lock(&s_audio_lock);
    if (g_audio.shuffle) {
        g_audio.current_track_idx = rand() % g_audio.total_tracks;
    } else {
        g_audio.current_track_idx = (g_audio.current_track_idx + 1) % g_audio.total_tracks;
    }
    g_audio.current_time_sec = 0;
    g_audio.is_playing = true;
    g_audio.is_paused = false;
    open_current_track_wav_locked();
    LightLock_Unlock(&s_audio_lock);
}

void audio_next_track(void) {
    audio_next();
}

void audio_prev(void) {
    if (bt_bridge_is_audio_active()) {
        bt_bridge_prev_track();
        return;
    }
    if (media_bridge_is_spotify_active()) {
        media_bridge_send_cmd(MEDIA_CMD_PREV, 0);
        return;
    }
    if (g_audio.total_tracks == 0) return;
    LightLock_Lock(&s_audio_lock);
    if (g_audio.current_time_sec > 3) {
        g_audio.current_time_sec = 0;
    } else {
        g_audio.current_track_idx = (g_audio.current_track_idx - 1 + g_audio.total_tracks) % g_audio.total_tracks;
        g_audio.current_time_sec = 0;
    }
    g_audio.is_playing = true;
    g_audio.is_paused = false;
    open_current_track_wav_locked();
    LightLock_Unlock(&s_audio_lock);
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

const char* audio_get_display_title(void) {
    if (bt_bridge_is_audio_active()) {
        return g_bt_bridge.track_title[0] ? g_bt_bridge.track_title : "Bluetooth Phone";
    }
    if (media_bridge_is_spotify_active()) {
        return g_media_bridge.spotify.title[0] ? g_media_bridge.spotify.title : "Spotify Connected";
    }
    audio_track_t* trk = audio_get_current_track();
    return trk ? trk->title : "No Track";
}

const char* audio_get_display_artist(void) {
    if (bt_bridge_is_audio_active()) {
        return g_bt_bridge.track_artist[0] ? g_bt_bridge.track_artist : "BT Phone Audio";
    }
    if (media_bridge_is_spotify_active()) {
        return g_media_bridge.spotify.artist[0] ? g_media_bridge.spotify.artist : "Spotify Remote";
    }
    audio_track_t* trk = audio_get_current_track();
    return trk ? trk->artist : "SD Jukebox";
}

bool audio_is_active_playing(void) {
    if (bt_bridge_is_audio_active()) {
        return g_bt_bridge.avrcp_playing || g_bt_bridge.a2dp_streaming;
    }
    if (media_bridge_is_spotify_active()) {
        return g_media_bridge.spotify.is_playing;
    }
    return g_audio.is_playing;
}

uint32_t audio_get_display_progress_sec(void) {
    if (bt_bridge_is_audio_active()) {
        return g_bt_bridge.progress_ms / 1000U;
    }
    if (media_bridge_is_spotify_active()) {
        return g_media_bridge.spotify.progress_ms / 1000U;
    }
    return g_audio.current_time_sec;
}

uint32_t audio_get_display_duration_sec(void) {
    if (bt_bridge_is_audio_active()) {
        uint32_t d = g_bt_bridge.duration_ms / 1000U;
        return (d > 0) ? d : 1;
    }
    if (media_bridge_is_spotify_active()) {
        uint32_t d = g_media_bridge.spotify.duration_ms / 1000U;
        return (d > 0) ? d : 1;
    }
    audio_track_t* trk = audio_get_current_track();
    return (trk && trk->duration_sec > 0) ? trk->duration_sec : 1;
}

void audio_toggle_shuffle(void) {
    g_audio.shuffle = !g_audio.shuffle;
}

void audio_toggle_repeat(void) {
    g_audio.repeat = !g_audio.repeat;
}

void audio_set_volume(float vol) {
    if (vol < 0.0f) vol = 0.0f;
    if (vol > 1.0f) vol = 1.0f;
    LightLock_Lock(&s_audio_lock);
    g_audio.volume = vol;
    audio_apply_channel_mix_locked();
    LightLock_Unlock(&s_audio_lock);
}

void audio_adjust_volume(float delta) {
    if (bt_bridge_is_audio_active() || bt_bridge_is_in_call()) {
        bt_bridge_adjust_volume(delta);
        return;
    }
    if (media_bridge_is_spotify_active()) {
        uint8_t step = (uint8_t)(fabsf(delta) * 100.0f);
        if (step < 5) step = 8;
        media_bridge_send_cmd((delta >= 0.0f) ? MEDIA_CMD_VOL_UP : MEDIA_CMD_VOL_DOWN, step);
        return;
    }
    audio_set_volume(g_audio.volume + delta);
}

void audio_duck_start(void) {
    if (!g_audio.ducking_enabled) return;
    g_audio.is_ducked = true;
    g_audio.target_duck_multiplier = 0.25f;
}

void audio_duck_release(void) {
    g_audio.is_ducked = false;
    g_audio.target_duck_multiplier = 1.0f;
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
    LightLock_Lock(&s_audio_lock);
    g_audio.driver_front_left_duck_only = enabled;
    audio_apply_channel_mix_locked();
    LightLock_Unlock(&s_audio_lock);
    bt_bridge_sync_duck_mix();
}

bool audio_is_driver_front_left_only(void) {
    return g_audio.driver_front_left_duck_only;
}

void audio_stream_refill(void) {
    if (!g_audio.is_playing || !g_audio.is_initialized) return;

    bool advance_track = false;
    LightLock_Lock(&s_audio_lock);
    if (s_wav_file && g_audio.wav_stream_active) {
        for (int i = 0; i < 2; i++) {
            if (s_music_wbuf[i].status == NDSP_WBUF_DONE || s_music_wbuf[i].status == NDSP_WBUF_FREE) {
                if (!s_wav_eof_reached) {
                    queue_wav_buf_locked(i);
                }
            }
        }
        uint32_t bps = s_wav_sample_rate * (uint32_t)s_wav_channels * (uint32_t)(s_wav_bits / 8);
        if (bps > 0) {
            g_audio.current_time_sec = s_wav_bytes_read / bps;
        }
        if (s_wav_eof_reached &&
            (s_music_wbuf[0].status == NDSP_WBUF_DONE || s_music_wbuf[0].status == NDSP_WBUF_FREE) &&
            (s_music_wbuf[1].status == NDSP_WBUF_DONE || s_music_wbuf[1].status == NDSP_WBUF_FREE)) {
            advance_track = true;
        }
    }
    LightLock_Unlock(&s_audio_lock);

    if (advance_track) {
        if (g_audio.repeat) audio_next();
        else audio_pause();
    }
}

void audio_update(void) {
    // Smoothly interpolate duck multiplier towards target
    if (fabsf(g_audio.current_duck_multiplier - g_audio.target_duck_multiplier) > 0.01f) {
        float step = (g_audio.target_duck_multiplier < g_audio.current_duck_multiplier) ? 0.12f : 0.05f;
        LightLock_Lock(&s_audio_lock);
        g_audio.current_duck_multiplier += (g_audio.target_duck_multiplier - g_audio.current_duck_multiplier) * step;
        audio_apply_channel_mix_locked();
        LightLock_Unlock(&s_audio_lock);
        bt_bridge_sync_duck_mix();
    }

    if (!g_audio.is_playing) return;

    // Fallback timer for non-WAV placeholder tracks
    if (!g_audio.wav_stream_active) {
        static uint32_t last_tick = 0;
        uint32_t now = osGetTime();
        if (now - last_tick >= 1000) {
            last_tick = now;
            g_audio.current_time_sec++;

            audio_track_t* trk = audio_get_current_track();
            if (trk && g_audio.current_time_sec >= trk->duration_sec) {
                audio_next();
            }
        }
    }
}
