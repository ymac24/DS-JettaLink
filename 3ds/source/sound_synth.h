#ifndef SOUND_SYNTH_H
#define SOUND_SYNTH_H

#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    TONE_AUDI_GROUP_B_5CYL      = 0, // Classic Audi Quattro Rally 5-Cylinder Warble (07K 1-2-4-5-3)
    TONE_V10_SUPERCAR           = 1, // High-revving V10 Screamer
    TONE_CYBER_TURBINE          = 2, // Sci-Fi Cyberpunk Electric Drive
    TONE_BMW_INLINE_6           = 3, // Silky Smooth Bavarian Naturally Aspirated Straight-6
    TONE_V8_CROSSPLANE_BURBLE   = 4, // Deep Throaty American Crossplane V8 Rumble
    TONE_ROTARY_BAP_BAP         = 5, // 2-Rotor Peripheral Port Wankel Rotary
    TONE_OFF                    = 6,
    TONE_PROFILE_COUNT          = 6
} synth_tone_profile_t;

typedef struct {
    bool enabled;                    // Master Synthesizer Toggle
    synth_tone_profile_t tone_mode; // Base Engine Tone Profile
    
    // Core Layers
    bool layer_turbo_bov;            // Turbo Spool Whine + Blow-Off Valve (BOV) Whoosh
    bool layer_overrun_pops;         // Exhaust Overrun Crackles, Pops & Bangs
    bool layer_upshift_fart;         // 09G Automatic Transmission Shift "DSG Braap"
    bool layer_supercharger;         // High-Pitched Supercharger Mechanical Whine
    
    // Pro V2.2 Expanded Layers
    bool layer_wastegate_flutter;    // Classic Rally Compressor Surge / Wastegate "Stututu"
    bool layer_dogbox_gear_whine;    // Straight-Cut Dog Box Racing Transmission Whine
    bool layer_anti_lag_shotgun;     // Violent 2-Step Anti-Lag Shotgun Bangs
    bool layer_tire_scrub_squeal;    // Dynamic Tire Scrub / Slip Acoustic Feedback
    bool layer_touge_speed_chime;    // Iconic 80s 105 km/h (65 mph) Japanese Highway Speed Chime

    // Volumes
    float master_volume;             // 0.0f to 1.0f
    float engine_tone_volume;        // 0.0f to 1.0f
    float sfx_volume;                // 0.0f to 1.0f

    // Driver Spatial Audio Routing (LHD VW Jetta SE: Front Left ONLY)
    bool  driver_alerts_front_left_only;
    bool  tactile_clicks_enabled;    // Pro V3.1 #12: 15ms FL tactile button click (Default OFF)

    // Live Transient State Tracking
    float last_throttle;
    float last_speed_mph;
    float last_lat_g;
    int   last_gear;
    uint32_t last_pop_time;
    uint32_t shift_fart_end_time;
    uint32_t bov_end_time;
    uint32_t flutter_end_time;
    uint32_t antilag_end_time;
    uint32_t speed_chime_timer;
} sound_synth_config_t;

typedef enum {
    DRIVER_ALERT_NONE = 0,
    DRIVER_ALERT_NAV_POST = 1,
    DRIVER_ALERT_NAV_2MILE = 2,
    DRIVER_ALERT_NAV_APPROACH = 3,
    DRIVER_ALERT_CAMERA = 4,
    DRIVER_ALERT_OVERSPEED = 5,
    DRIVER_ALERT_BLACK_ICE = 6,
    DRIVER_ALERT_GRADE_GEAR = 7,
    DRIVER_ALERT_BRAKE_FADE = 8,
    DRIVER_ALERT_POWERTRAIN = 9
} driver_alert_type_t;

void synth_init(void);
void synth_cleanup(void);
void synth_update(float rpm, float throttle_pct, float map_kpa, int current_gear,
                  float speed_mph, float lat_g);

// Control API
void synth_toggle_master(void);
void synth_set_tone_mode(synth_tone_profile_t mode);
void synth_cycle_tone_mode(void);
const char* synth_get_tone_name(synth_tone_profile_t mode);
void synth_toggle_layer(int layer_idx); // 0..8
void synth_set_volume(float vol);

// Navigation & Driver Alert Chime Engine (Dedicated Channel 2 -> Front Left Only)
void synth_trigger_nav_chime(int chime_type);
void synth_trigger_driver_alert(driver_alert_type_t alert_type);
void synth_set_driver_alerts_front_left_only(bool enabled);
bool synth_is_driver_alerts_front_left_only(void);

// Pro V3.1 #12: Eyes-Free Front-Left Tactile Button Click (STRICT DEFAULT: OFF)
void synth_set_tactile_clicks_enabled(bool enabled);
void synth_toggle_tactile_clicks(void);
bool synth_is_tactile_clicks_enabled(void);
void synth_trigger_tactile_click(void);

extern sound_synth_config_t g_synth;

#ifdef __cplusplus
}
#endif

#endif // SOUND_SYNTH_H
