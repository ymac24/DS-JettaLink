#include "sound_synth.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define SYNTH_SAMPLE_RATE 44100
#define SYNTH_BUFFER_SAMPLES 2048
#define SYNTH_LUT_BITS 10
#define SYNTH_LUT_SIZE (1 << SYNTH_LUT_BITS)
#define SYNTH_LUT_MASK (SYNTH_LUT_SIZE - 1)
#define SYNTH_TWO_PI   6.2831853f
#define SYNTH_INV_TWO_PI_LUT (1024.0f / 6.2831853f)

sound_synth_config_t g_synth;

static float s_sin_lut[SYNTH_LUT_SIZE];
static bool  s_sin_lut_ready = false;
static uint32_t s_rng_state = 0x13579BDFu;
static bool  s_alert_buf_cleared = false;

static inline float fast_sin_lut(float phase) {
    uint32_t idx = (uint32_t)(phase * SYNTH_INV_TWO_PI_LUT);
    return s_sin_lut[idx & SYNTH_LUT_MASK];
}

static inline float fast_noise_f(void) {
    uint32_t x = s_rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s_rng_state = x;
    return ((float)(x & 0xFFFFu) * (2.0f / 65535.0f)) - 1.0f;
}

static int16_t* s_synth_pcm_buffer = NULL;
static ndspWaveBuf s_synth_wave_buf;
static int16_t* s_alert_pcm_buffer = NULL;
static ndspWaveBuf s_alert_wave_buf;
static float s_phase = 0.0f;
static float s_bov_phase = 0.0f;
static float s_flutter_phase = 0.0f;
static float s_gear_whine_phase = 0.0f;
static float s_chime_phase = 0.0f;
static uint32_t s_nav_chime_end_time = 0;
static float s_nav_chime_phase = 0.0f;
static float s_nav_chime_freq = 0.0f;
static driver_alert_type_t s_active_alert_type = DRIVER_ALERT_NONE;
static bool  s_ndsp_active = false;
static bool  s_alert_ndsp_active = false;

static void synth_apply_alert_channel_mix(void) {
    if (!s_alert_ndsp_active) return;
    float alert_mix[12] = { 0 };
    alert_mix[0] = 0.90f; // Front Left ONLY (Driver)
    alert_mix[1] = g_synth.driver_alerts_front_left_only ? 0.0f : 0.90f; // Front Right = 0.0f
    alert_mix[2] = 0.0f;  // Back Left = 0.0f
    alert_mix[3] = 0.0f;  // Back Right = 0.0f
    ndspChnSetMix(2, alert_mix);
}

static const char* s_tone_names[TONE_PROFILE_COUNT] = {
    "Audi Group B 5-Cyl",
    "V10 Screamer",
    "Cyber Turbine",
    "BMW Inline-6 NA",
    "V8 Crossplane Muscle",
    "Rotary 2-Rotor Braap"
};

const char* synth_get_tone_name(synth_tone_profile_t mode) {
    if (mode >= 0 && mode < TONE_PROFILE_COUNT) {
        return s_tone_names[mode];
    }
    return "Off";
}

void synth_init(void) {
    memset(&g_synth, 0, sizeof(g_synth));
    if (!s_sin_lut_ready) {
        for (int i = 0; i < SYNTH_LUT_SIZE; i++) {
            s_sin_lut[i] = sinf(((float)i / (float)SYNTH_LUT_SIZE) * SYNTH_TWO_PI);
        }
        s_sin_lut_ready = true;
    }
    s_alert_buf_cleared = false;
    g_synth.enabled = true;
    g_synth.tone_mode = TONE_AUDI_GROUP_B_5CYL;
    g_synth.layer_turbo_bov = true;
    g_synth.layer_overrun_pops = true;
    g_synth.layer_upshift_fart = true;
    g_synth.layer_supercharger = false;

    // Pro V2.2 New Layers
    g_synth.layer_wastegate_flutter = true;
    g_synth.layer_dogbox_gear_whine = false;
    g_synth.layer_anti_lag_shotgun = false;
    g_synth.layer_tire_scrub_squeal = true;
    g_synth.layer_touge_speed_chime = false;

    g_synth.master_volume = 0.70f;
    g_synth.engine_tone_volume = 0.65f;
    g_synth.sfx_volume = 0.80f;
    g_synth.driver_alerts_front_left_only = true;
    g_synth.tactile_clicks_enabled = false; // Pro V3.1 #12: STRICT DEFAULT OFF

    // Allocate 16-bit stereo PCM buffer for Channel 1 (Engine Synth)
    s_synth_pcm_buffer = (int16_t*)linearAlloc(SYNTH_BUFFER_SAMPLES * 2 * sizeof(int16_t));
    if (s_synth_pcm_buffer) {
        memset(s_synth_pcm_buffer, 0, SYNTH_BUFFER_SAMPLES * 2 * sizeof(int16_t));

        // Configure ndsp Channel 1 for Synthesizer (Channel 0 reserved for Jukebox music)
        ndspChnReset(1);
        ndspChnSetInterp(1, NDSP_INTERP_LINEAR);
        ndspChnSetRate(1, (float)SYNTH_SAMPLE_RATE);
        ndspChnSetFormat(1, NDSP_FORMAT_STEREO_PCM16);

        float mix[12] = { 0 };
        mix[0] = g_synth.master_volume; // Left
        mix[1] = g_synth.master_volume; // Right
        ndspChnSetMix(1, mix);

        memset(&s_synth_wave_buf, 0, sizeof(s_synth_wave_buf));
        s_synth_wave_buf.data_vaddr = s_synth_pcm_buffer;
        s_synth_wave_buf.nsamples = SYNTH_BUFFER_SAMPLES;
        s_synth_wave_buf.looping = true;
        s_synth_wave_buf.status = NDSP_WBUF_FREE;

        DSP_FlushDataCache(s_synth_pcm_buffer, SYNTH_BUFFER_SAMPLES * 2 * sizeof(int16_t));
        ndspChnWaveBufAdd(1, &s_synth_wave_buf);
        s_ndsp_active = true;
    }

    // Allocate dedicated 16-bit PCM buffer for Channel 2 (Driver Alerts -> Front Left ONLY)
    s_alert_pcm_buffer = (int16_t*)linearAlloc(SYNTH_BUFFER_SAMPLES * 2 * sizeof(int16_t));
    if (s_alert_pcm_buffer) {
        memset(s_alert_pcm_buffer, 0, SYNTH_BUFFER_SAMPLES * 2 * sizeof(int16_t));

        ndspChnReset(2);
        ndspChnSetInterp(2, NDSP_INTERP_LINEAR);
        ndspChnSetRate(2, (float)SYNTH_SAMPLE_RATE);
        ndspChnSetFormat(2, NDSP_FORMAT_STEREO_PCM16);

        memset(&s_alert_wave_buf, 0, sizeof(s_alert_wave_buf));
        s_alert_wave_buf.data_vaddr = s_alert_pcm_buffer;
        s_alert_wave_buf.nsamples = SYNTH_BUFFER_SAMPLES;
        s_alert_wave_buf.looping = true;
        s_alert_wave_buf.status = NDSP_WBUF_FREE;

        s_alert_ndsp_active = true;
        synth_apply_alert_channel_mix();

        DSP_FlushDataCache(s_alert_pcm_buffer, SYNTH_BUFFER_SAMPLES * 2 * sizeof(int16_t));
        ndspChnWaveBufAdd(2, &s_alert_wave_buf);
    }
}

void synth_cleanup(void) {
    if (s_ndsp_active) {
        ndspChnReset(1);
        s_ndsp_active = false;
    }
    if (s_synth_pcm_buffer) {
        linearFree(s_synth_pcm_buffer);
        s_synth_pcm_buffer = NULL;
    }
    if (s_alert_ndsp_active) {
        ndspChnReset(2);
        s_alert_ndsp_active = false;
    }
    if (s_alert_pcm_buffer) {
        linearFree(s_alert_pcm_buffer);
        s_alert_pcm_buffer = NULL;
    }
}

void synth_set_driver_alerts_front_left_only(bool enabled) {
    g_synth.driver_alerts_front_left_only = enabled;
    synth_apply_alert_channel_mix();
}

bool synth_is_driver_alerts_front_left_only(void) {
    return g_synth.driver_alerts_front_left_only;
}

void synth_set_tactile_clicks_enabled(bool enabled) {
    g_synth.tactile_clicks_enabled = enabled;
}

void synth_toggle_tactile_clicks(void) {
    g_synth.tactile_clicks_enabled = !g_synth.tactile_clicks_enabled;
}

bool synth_is_tactile_clicks_enabled(void) {
    return g_synth.tactile_clicks_enabled;
}

void synth_trigger_tactile_click(void) {
    if (!g_synth.tactile_clicks_enabled || !s_alert_ndsp_active) return;
    u32 now = osGetTime();
    // Never interrupt an active higher-priority safety/nav chime
    if (now < s_nav_chime_end_time) return;
    s_active_alert_type  = DRIVER_ALERT_NONE;
    s_nav_chime_freq     = 1420.0f;
    s_nav_chime_end_time = now + 22; // Crisp ~15-22ms Front-Left tactile tick
}

void synth_toggle_master(void) {
    g_synth.enabled = !g_synth.enabled;
    if (s_ndsp_active) {
        float vol = g_synth.enabled ? g_synth.master_volume : 0.0f;
        float mix[12] = { 0 };
        mix[0] = vol;
        mix[1] = vol;
        ndspChnSetMix(1, mix);
    }
}

void synth_set_tone_mode(synth_tone_profile_t mode) {
    if (mode >= 0 && mode <= TONE_OFF) {
        g_synth.tone_mode = mode;
    }
}

void synth_cycle_tone_mode(void) {
    g_synth.tone_mode = (synth_tone_profile_t)((g_synth.tone_mode + 1) % (TONE_PROFILE_COUNT + 1));
}

void synth_toggle_layer(int layer_idx) {
    switch (layer_idx) {
        case 0: g_synth.layer_turbo_bov = !g_synth.layer_turbo_bov; break;
        case 1: g_synth.layer_overrun_pops = !g_synth.layer_overrun_pops; break;
        case 2: g_synth.layer_upshift_fart = !g_synth.layer_upshift_fart; break;
        case 3: g_synth.layer_supercharger = !g_synth.layer_supercharger; break;
        case 4: g_synth.layer_wastegate_flutter = !g_synth.layer_wastegate_flutter; break;
        case 5: g_synth.layer_dogbox_gear_whine = !g_synth.layer_dogbox_gear_whine; break;
        case 6: g_synth.layer_anti_lag_shotgun = !g_synth.layer_anti_lag_shotgun; break;
        case 7: g_synth.layer_tire_scrub_squeal = !g_synth.layer_tire_scrub_squeal; break;
        case 8: g_synth.layer_touge_speed_chime = !g_synth.layer_touge_speed_chime; break;
    }
}

void synth_set_volume(float vol) {
    if (vol < 0.0f) vol = 0.0f;
    if (vol > 1.0f) vol = 1.0f;
    g_synth.master_volume = vol;
    if (s_ndsp_active && g_synth.enabled) {
        float mix[12] = { 0 };
        mix[0] = vol;
        mix[1] = vol;
        ndspChnSetMix(1, mix);
    }
}

void synth_update(float rpm, float throttle_pct, float map_kpa, int current_gear,
                  float speed_mph, float lat_g) {
    u32 now_ms = osGetTime();

    // Japanese 105 km/h (65 mph) speed chime detector
    bool chime_active = false;
    if (g_synth.enabled && g_synth.layer_touge_speed_chime && speed_mph >= 65.0f) {
        g_synth.speed_chime_timer++;
        if ((g_synth.speed_chime_timer % 30) < 15) { // 500ms on, 500ms off
            chime_active = true;
        }
    } else {
        g_synth.speed_chime_timer = 0;
    }

    // -------------------------------------------------------------------------
    // 0. Dedicated Channel 2 Driver Alert Renderer (Front Left ONLY when enabled)
    // Always active even if Engine Synthesizer master toggle is OFF
    // -------------------------------------------------------------------------
    if (s_alert_pcm_buffer) {
        bool alert_playing = (now_ms < s_nav_chime_end_time);
        bool touge_on_fl = (chime_active && g_synth.driver_alerts_front_left_only);

        if (alert_playing || touge_on_fl) {
            s_alert_buf_cleared = false;
            float alert_f = s_nav_chime_freq;
            float alert_env = 0.55f;
            if (alert_playing) {
                if (s_active_alert_type == DRIVER_ALERT_BLACK_ICE) {
                    bool hi = ((now_ms / 120) % 2) == 1;
                    alert_f = hi ? 1318.51f : 1046.50f;
                } else if (s_active_alert_type == DRIVER_ALERT_CAMERA ||
                           s_active_alert_type == DRIVER_ALERT_OVERSPEED ||
                           s_active_alert_type == DRIVER_ALERT_BRAKE_FADE) {
                    alert_env = (((now_ms / 80) % 2) == 0) ? 0.65f : 0.20f;
                }
            }
            const float alert_inc = (alert_f * SYNTH_TWO_PI) / (float)SYNTH_SAMPLE_RATE;
            const float chime_inc = (784.0f * SYNTH_TWO_PI) / (float)SYNTH_SAMPLE_RATE;

            for (int i = 0; i < SYNTH_BUFFER_SAMPLES; i++) {
                float alert_sample = 0.0f;
                if (alert_playing) {
                    s_nav_chime_phase += alert_inc;
                    if (s_nav_chime_phase > SYNTH_TWO_PI) s_nav_chime_phase -= SYNTH_TWO_PI;
                    alert_sample += fast_sin_lut(s_nav_chime_phase) * alert_env;
                }
                if (touge_on_fl) {
                    s_chime_phase += chime_inc;
                    if (s_chime_phase > SYNTH_TWO_PI) s_chime_phase -= SYNTH_TWO_PI;
                    alert_sample += fast_sin_lut(s_chime_phase) * 0.25f;
                }
                if (alert_sample > 0.95f) alert_sample = 0.95f;
                if (alert_sample < -0.95f) alert_sample = -0.95f;

                int16_t alert_pcm = (int16_t)(alert_sample * 32767.0f);
                s_alert_pcm_buffer[i * 2]     = alert_pcm; // Front Left (Driver)
                s_alert_pcm_buffer[i * 2 + 1] = g_synth.driver_alerts_front_left_only ? 0 : alert_pcm; // Front Right strictly 0
            }
            DSP_FlushDataCache(s_alert_pcm_buffer, SYNTH_BUFFER_SAMPLES * 2 * sizeof(int16_t));
        } else if (!s_alert_buf_cleared) {
            memset(s_alert_pcm_buffer, 0, SYNTH_BUFFER_SAMPLES * 2 * sizeof(int16_t));
            DSP_FlushDataCache(s_alert_pcm_buffer, SYNTH_BUFFER_SAMPLES * 2 * sizeof(int16_t));
            s_alert_buf_cleared = true;
        }
    }

    if (!g_synth.enabled || !s_synth_pcm_buffer) return;

    // -------------------------------------------------------------------------
    // 1. Transient Detectors
    // -------------------------------------------------------------------------
    float throttle_delta = throttle_pct - g_synth.last_throttle;

    // Detect Rapid Throttle Lift-Off -> Blow-Off Valve (BOV) Whoosh
    if (throttle_delta < -35.0f && g_synth.last_throttle > 50.0f && map_kpa > 115.0f && g_synth.layer_turbo_bov) {
        g_synth.bov_end_time = now_ms + 450; // 450ms whoosh
    }

    // Detect Moderate Throttle Lift -> Wastegate Compressor Flutter ("Stututu")
    if (throttle_delta < -20.0f && throttle_delta >= -35.0f && map_kpa > 110.0f && g_synth.layer_wastegate_flutter) {
        g_synth.flutter_end_time = now_ms + 650; // 650ms flutter sequence
    }

    // Detect Upshift under load -> 09G DSG Shift Braap
    if (current_gear > g_synth.last_gear && g_synth.last_gear > 0 && throttle_pct > 30.0f && g_synth.layer_upshift_fart) {
        g_synth.shift_fart_end_time = now_ms + 180; // 180ms braap
    }

    // Overrun Pops & Crackles (Deceleration between 2200 and 4800 RPM with 0% throttle)
    bool trigger_pop = false;
    if (throttle_pct < 3.0f && rpm > 2200.0f && rpm < 4800.0f && g_synth.layer_overrun_pops) {
        if (now_ms - g_synth.last_pop_time > 120 && (rand() % 100 < 35)) {
            trigger_pop = true;
            g_synth.last_pop_time = now_ms;
        }
    }

    // Anti-lag shotgun bang (Heavy decel from high RPM)
    bool trigger_antilag = false;
    if (throttle_pct < 2.0f && rpm > 4500.0f && g_synth.layer_anti_lag_shotgun) {
        if (now_ms - g_synth.antilag_end_time > 300 && (rand() % 100 < 40)) {
            trigger_antilag = true;
            g_synth.antilag_end_time = now_ms + 250;
        }
    }

    g_synth.last_throttle = throttle_pct;
    g_synth.last_gear = current_gear;
    g_synth.last_speed_mph = speed_mph;
    g_synth.last_lat_g = lat_g;

    // -------------------------------------------------------------------------
    // 2. Frequency Calculations
    // -------------------------------------------------------------------------
    float base_hz = (rpm / 60.0f) * 2.5f; // 5-Cylinder firing frequency: 2.5 pulses/rev
    if (g_synth.tone_mode == TONE_BMW_INLINE_6) {
        base_hz = (rpm / 60.0f) * 3.0f; // 6-Cylinder: 3 pulses/rev
    } else if (g_synth.tone_mode == TONE_V8_CROSSPLANE_BURBLE) {
        base_hz = (rpm / 60.0f) * 4.0f; // V8: 4 pulses/rev
    } else if (g_synth.tone_mode == TONE_ROTARY_BAP_BAP) {
        base_hz = (rpm / 60.0f) * 3.0f; // 2-Rotor eccentric shaft output
    } else if (g_synth.tone_mode == TONE_V10_SUPERCAR) {
        base_hz = (rpm / 60.0f) * 5.0f; // V10: 5 pulses/rev
    } else if (g_synth.tone_mode == TONE_CYBER_TURBINE) {
        base_hz = 120.0f + (rpm / 7000.0f) * 1200.0f;
    }

    if (base_hz < 15.0f) base_hz = 15.0f;
    if (base_hz > 2000.0f) base_hz = 2000.0f;

    float phase_inc = (base_hz * SYNTH_TWO_PI) / (float)SYNTH_SAMPLE_RATE;
    float load_factor = (throttle_pct / 100.0f) * 0.7f + 0.3f;
    float whine_inc = ((400.0f + (speed_mph * 18.0f)) * SYNTH_TWO_PI) / (float)SYNTH_SAMPLE_RATE;
    float squeal_inc = ((950.0f + (fabsf(lat_g) * 300.0f)) * SYNTH_TWO_PI) / (float)SYNTH_SAMPLE_RATE;
    float chime_inc = (784.0f * SYNTH_TWO_PI) / (float)SYNTH_SAMPLE_RATE;
    float sc_gain = 0.15f * (throttle_pct / 100.0f);
    bool flutter_on = (now_ms < g_synth.flutter_end_time && g_synth.layer_wastegate_flutter);
    bool bov_on     = (now_ms < g_synth.bov_end_time && g_synth.layer_turbo_bov);
    bool fart_on    = (now_ms < g_synth.shift_fart_end_time && g_synth.layer_upshift_fart);
    bool squeal_on  = (g_synth.layer_tire_scrub_squeal && fabsf(lat_g) > 0.75f && speed_mph > 15.0f);
    bool chime_ch1  = (chime_active && !g_synth.driver_alerts_front_left_only);
    float sc_phase_scale = 4.8f;

    // -------------------------------------------------------------------------
    // 3. Audio Synthesis Buffer Fill (Zero-Trig LUT + Xorshift32 DSP Inner Loop)
    // -------------------------------------------------------------------------
    for (int i = 0; i < SYNTH_BUFFER_SAMPLES; i++) {
        float sample = 0.0f;

        // Base Engine Profile Synthesis
        if (g_synth.tone_mode != TONE_OFF) {
            float s1 = fast_sin_lut(s_phase);
            float s2 = fast_sin_lut(s_phase * 2.0f);
            float s3 = fast_sin_lut(s_phase * 3.0f);

            switch (g_synth.tone_mode) {
                case TONE_AUDI_GROUP_B_5CYL:
                    sample = (s1 * 0.55f) + (s2 * 0.25f) + (fast_sin_lut(s_phase * 2.5f) * 0.30f) + (s3 * 0.15f);
                    break;

                case TONE_V10_SUPERCAR:
                    sample = (s1 * 0.35f) + (s2 * 0.35f) + (fast_sin_lut(s_phase * 4.0f) * 0.20f) + (fast_sin_lut(s_phase * 5.0f) * 0.15f);
                    break;

                case TONE_CYBER_TURBINE:
                    sample = (s1 * 0.7f) + (fast_sin_lut(s_phase * 3.1415f) * 0.3f);
                    break;

                case TONE_BMW_INLINE_6:
                    sample = (s1 * 0.50f) + (s2 * 0.28f) + (s3 * 0.22f) + (fast_sin_lut(s_phase * 6.0f) * 0.10f);
                    break;

                case TONE_V8_CROSSPLANE_BURBLE:
                    sample = (s1 * 0.60f) + (fast_sin_lut(s_phase * 0.5f) * 0.35f) + (s2 * 0.25f);
                    break;

                case TONE_ROTARY_BAP_BAP:
                    sample = (s1 * 0.40f) + (s2 * 0.35f) + (fast_sin_lut(s_phase * 9.0f) * 0.25f);
                    break;

                default:
                    break;
            }

            sample *= g_synth.engine_tone_volume * load_factor;
        }

        s_phase += phase_inc;
        if (s_phase > SYNTH_TWO_PI) s_phase -= SYNTH_TWO_PI;

        // Layer: Turbo Spool Whine + Supercharger Whine
        if (g_synth.layer_supercharger) {
            sample += fast_sin_lut(s_phase * sc_phase_scale) * sc_gain;
        }

        // Layer: Dog Box Straight-Cut Racing Transmission Whine
        if (g_synth.layer_dogbox_gear_whine && speed_mph > 5.0f) {
            s_gear_whine_phase += whine_inc;
            if (s_gear_whine_phase > SYNTH_TWO_PI) s_gear_whine_phase -= SYNTH_TWO_PI;
            sample += fast_sin_lut(s_gear_whine_phase) * 0.18f;
        }

        // Layer: Wastegate Flutter ("Stututu")
        if (flutter_on) {
            s_flutter_phase += 0.08f;
            if (s_flutter_phase > SYNTH_TWO_PI) s_flutter_phase -= SYNTH_TWO_PI;
            float flutter_amp = (fast_sin_lut(s_flutter_phase * 18.0f) > 0.0f) ? 0.35f : -0.1f;
            float white_noise = fast_noise_f();
            sample += (white_noise * 0.25f + flutter_amp * 0.20f) * g_synth.sfx_volume;
        }

        // Layer: Blow-Off Valve (BOV) Whoosh
        if (bov_on) {
            sample += fast_noise_f() * 0.40f * g_synth.sfx_volume;
        }

        // Layer: 09G Shift Fart (Ignition Cut DSG Braap)
        if (fart_on) {
            sample = (sample * 0.2f) + (fast_noise_f() * 0.75f * g_synth.sfx_volume);
        }

        // Layer: Overrun Pops & Bangs
        if (trigger_pop) {
            sample += fast_noise_f() * 0.85f * g_synth.sfx_volume;
        }

        // Layer: Anti-lag Shotgun Bang
        if (trigger_antilag) {
            sample += fast_noise_f() * 1.2f * g_synth.sfx_volume;
        }

        // Layer: Tire Scrub Squeal (Hard cornering > 0.75G)
        if (squeal_on) {
            s_bov_phase += squeal_inc;
            if (s_bov_phase > SYNTH_TWO_PI) s_bov_phase -= SYNTH_TWO_PI;
            sample += fast_sin_lut(s_bov_phase) * 0.22f;
        }

        // Layer: 80s Highway Speed Chime on Channel 1 ONLY when FL-only alert routing is OFF
        if (chime_ch1) {
            s_chime_phase += chime_inc;
            if (s_chime_phase > SYNTH_TWO_PI) s_chime_phase -= SYNTH_TWO_PI;
            sample += fast_sin_lut(s_chime_phase) * 0.25f;
        }

        // Master Volume & Soft Saturation Limiter
        sample *= g_synth.master_volume;
        if (sample > 0.95f) sample = 0.95f;
        if (sample < -0.95f) sample = -0.95f;

        int16_t pcm_sample = (int16_t)(sample * 32767.0f);
        s_synth_pcm_buffer[i * 2]     = pcm_sample; // Left
        s_synth_pcm_buffer[i * 2 + 1] = pcm_sample; // Right
    }

    DSP_FlushDataCache(s_synth_pcm_buffer, SYNTH_BUFFER_SAMPLES * 2 * sizeof(int16_t));
}

void synth_trigger_driver_alert(driver_alert_type_t alert_type) {
    if (alert_type == DRIVER_ALERT_NONE) return;
    uint32_t now = osGetTime();
    s_nav_chime_phase = 0.0f;
    s_active_alert_type = alert_type;

    if (alert_type == DRIVER_ALERT_NAV_POST) {
        // 1: Post-Instruction confirmation chime (E5 harmonic, 659 Hz for 400ms)
        s_nav_chime_freq = 659.25f;
        s_nav_chime_end_time = now + 400;
    } else if (alert_type == DRIVER_ALERT_NAV_2MILE) {
        // 2: 2-Mile advance notification chime (C5 attention, 523 Hz for 500ms)
        s_nav_chime_freq = 523.25f;
        s_nav_chime_end_time = now + 500;
    } else if (alert_type == DRIVER_ALERT_BLACK_ICE) {
        // 6: Black Ice crystal frost warning (1046.50 Hz pulsing for 700ms)
        s_nav_chime_freq = 1046.50f;
        s_nav_chime_end_time = now + 700;
    } else if (alert_type == DRIVER_ALERT_GRADE_GEAR) {
        // 7: 09G Grade / Gear recommendation chime (D5, 587.33 Hz for 450ms)
        s_nav_chime_freq = 587.33f;
        s_nav_chime_end_time = now + 450;
    } else if (alert_type == DRIVER_ALERT_BRAKE_FADE) {
        // 8: Rotor Brake Fade critical tone (B5, 987.77 Hz pulsing for 750ms)
        s_nav_chime_freq = 987.77f;
        s_nav_chime_end_time = now + 750;
    } else if (alert_type == DRIVER_ALERT_POWERTRAIN) {
        // 9: Powertrain / Cold Protection / 09G Flare tone (F#5, 740.00 Hz for 550ms)
        s_nav_chime_freq = 740.00f;
        s_nav_chime_end_time = now + 550;
    } else {
        // 3/4/5: Approach / Camera / Overspeed warning chime (A5 warning pulse, 880 Hz for 650ms)
        s_nav_chime_freq = 880.00f;
        s_nav_chime_end_time = now + 650;
    }
}

void synth_trigger_nav_chime(int chime_type) {
    synth_trigger_driver_alert((driver_alert_type_t)chime_type);
}
