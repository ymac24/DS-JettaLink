#ifndef LAYOUT_MANAGER_H
#define LAYOUT_MANAGER_H

#include <3ds.h>
#include "telemetry.h"
#include "theme.h"
#include "safety_monitor.h"
#include "fuel_coach.h"
#include "mii_copilot.h"
#include "sound_synth.h"
#include "navigation.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LAYOUT_DUAL_DIAL = 0,         // Left Dial (RPM) + Right Dial (Speed) + Center MFA
    LAYOUT_QUAD_TILES = 1,        // 4 Large Digital Tiles with mini bar gauges
    LAYOUT_RACE_SWEEP = 2,        // Top Shift Light Bar + Center Speed + 4 Telemetry Blocks
    LAYOUT_TELEMETRY_GRID = 3,    // 6-8 Parameter Diagnostic Telemetry Grid
    LAYOUT_3D_CAR_MODEL = 4,      // Interactive 3D Jetta + 3D Mii Co-Pilot in Cockpit
    LAYOUT_DYNAMICS_RADAR = 5,    // Friction Circle G-Meter + 4-Wheel Speed Radar
    LAYOUT_5CYL_PENTAGRAM = 6,    // 2.5L 07K 5-Cylinder Combustion Health Pentagram
    LAYOUT_TRANSMISSION_HUD = 7,  // Aisin 09G Gear, ATF Temp & TCC Lockup Monitor
    LAYOUT_NAV_MAP_FULL = 8,      // Full-Screen Satellite Navigation Map + Speed Camera Radar
    LAYOUT_NAV_SPLIT_CLUSTER = 9, // Split: Left Map/Turn HUD + Right 2.5L Engine Cluster
    LAYOUT_JUKEBOX_HUD = 10,      // Full SD Jukebox Media Player + Telemetry Strip
    LAYOUT_SAFETY_TIRE_RADAR = 11,// Speed Camera Distance Countdown & 4-Wheel Tire Imbalance
    LAYOUT_HYPERMILING_COACH = 12,// Live Trip Fuel Cost & Animated Hypermiling Guy Mascot
    LAYOUT_SERVICE_TRACKER = 13,  // Comprehensive Maintenance Countdown & Service Clock HUD
    LAYOUT_COUNT = 14
} layout_style_id_t;

// Modular 200x240 Split-Pane HUD Modules (D.4)
typedef enum {
    SPLIT_PANE_NAV_MAP = 0,
    SPLIT_PANE_TELEMETRY_DIALS = 1,
    SPLIT_PANE_ELEVATION_GRADE = 2,
    SPLIT_PANE_POWERTRAIN_DIAG = 3,
    SPLIT_PANE_SAFETY_WEATHER = 4,
    SPLIT_PANE_JUKEBOX_MEDIA = 5,
    SPLIT_PANE_3D_JETTA_CHASSIS = 6,
    SPLIT_PANE_GFORCE_DYNAMICS = 7,
    SPLIT_PANE_COUNT = 8
} split_pane_module_t;

typedef struct {
    layout_style_id_t    style;
    dashboard_theme_id_t theme;
    units_system_t       units;
    connection_mode_t    conn_mode;
    
    // Configurable PID assignments for each gauge slot (Slot 0 to 7)
    obd_pid_id_t slot_pids[MAX_GAUGE_SLOTS];

    // Graphic Sizing and Scaling Options
    float gauge_scale;        // Scale factor for circular dial gauges (0.5x to 1.5x)
    float tile_scale;         // Scale factor for digital cards (0.5x to 1.5x)
    float text_scale;         // Global font scale factor (0.6x to 1.4x)
    float model_3d_scale;     // Scale factor for 3D Jetta model (0.5x to 2.0x)
    float shift_bar_scale;    // Scale factor for race shift LED bar (0.5x to 1.5x)
    float map_scale;          // Map rendering zoom/scale (0.5x to 1.5x)

    // Feature Toggles and Preferences (Pro V3.0)
    bool  camera_alerts_enabled;
    bool  tire_monitor_enabled;    // STRICT DEFAULT: FALSE
    bool  hypermiling_guy_enabled; // STRICT DEFAULT: FALSE
    float gas_price_per_gal;       // Default $3.89
    
    // Mii Co-Pilot Preferences
    mii_placement_mode_t mii_mode; // Inside car (0), Outside car (1), Off (2)
    uint32_t mii_behavior_mask;    // Bitmask of active behaviors

    // Sound Synthesizer Preferences
    bool  synth_master_enabled;
    uint8_t synth_tone_mode;
    bool  synth_turbo_bov;
    bool  synth_overrun_pops;
    bool  synth_upshift_fart;
    bool  synth_supercharger;
    bool  synth_wastegate_flutter;
    bool  synth_dogbox_gear_whine;
    bool  synth_anti_lag_shotgun;
    bool  synth_tire_scrub_squeal;
    bool  synth_touge_speed_chime;
    float synth_volume;

    // Waze-Style Speed Limit Preferences
    bool  speed_limit_enabled;
    uint8_t speed_limit_source; // 0: Auto, 1: Manual
    int   manual_speed_limit;

    // Pro V2.3 Powertrain Diagnostics, Brake Physics, Ducking & Corner Advisory
    bool  shift_analyzer_enabled;  // 09G transmission shift flare analyzer
    bool  carbon_check_enabled;    // 07K carbon buildup & idle vacuum check
    bool  octane_meter_enabled;    // 5-cylinder octane & knock adaptation meter
    bool  cold_protection_enabled; // Cold engine/transmission protection alert
    bool  brake_thermal_enabled;   // Brake thermal load & friction fade estimator
    bool  audio_ducking_enabled;   // Smart SD Jukebox audio ducking
    bool  corner_advisory_enabled; // Navigation on-map corner entry speed advisory

    // Pro V2.4 Accessibility & Voice Prompts
    bool            voice_prompts_enabled;       // Navigation voice prompts & synthesized chimes
    nav_verbosity_t nav_verbosity;               // Audio verbosity (Detailed, Standard, Minimal, Alerts Only)
    bool            turn_speed_enabled;          // Separate switch: turn entry speed audio & display
    bool            accessibility_high_contrast; // High-contrast visual readability mode

    // Pro V2.4 C.1, C.2, D.1, D.2, D.4 & Front-Left Driver Audio Routing
    bool                black_ice_enabled;            // C.1 Barometric & ambient black ice warning
    bool                grade_advisor_enabled;        // C.2 Elevation profile & suggested 09G gear
    bool                stereo_3d_depth_enabled;      // D.1 3D stereoscopic parallax depth layering
    bool                gravel_gui_enabled;           // D.2 Oversized 'Gravel GUI' touch mode (Default OFF)
    bool                driver_alerts_front_left_only;// Driver alerts restricted to Front-Left speaker
    split_pane_module_t split_left_pane;              // D.4 Left split pane module
    split_pane_module_t split_right_pane;             // D.4 Right split pane module

    // Pro V2.4 Headroom Features (Dead-Reckoning, Battery Health, 3D Cam, Auto-Zoom, Auto Day/Night, Config Sync)
    bool                 dead_reckoning_enabled;
    bool                 battery_monitor_enabled;
    bool                 perspective_3d_map_enabled;
    bool                 speed_auto_zoom_enabled;
    bool                 auto_day_night_enabled;
    dashboard_theme_id_t auto_day_theme;
    dashboard_theme_id_t auto_night_theme;
    bool                 config_sync_server_enabled;  // STRICT OPTION: Default OFF
    bool                 config_sync_server_persist;  // STRICT OPTION: Default OFF

    // Pro V2.5 Hardware Profile & Persistent Power Saver
    bool                 hw_model_selected;
    uint8_t              hw_model;                    // 0: Old 3DS (60FPS Opt), 1: New 3DS
    bool                 power_saver_enabled;
    bool                 bottom_half_rate_enabled;

    // Pro V3.0 Connected Media Bridge (STRICT DEFAULTS: BOTH OFF)
    bool                 music_receiver_enabled;      // Option 1 & #10: Wireless SD Drop/Files (:8081)
    bool                 spotify_remote_enabled;      // Option 2: Official Spotify Remote HUD
    uint8_t              media_source_mode;           // 0: AUTO, 1: SPOTIFY, 2: SD_LOCAL

    // Pro V3.1 QoL, Diagnostics & Connected Features (Persistent User Choices)
    bool                 led_master_enabled;          // #1 RGB Hinge LED Master (Default OFF)
    bool                 led_alerts_enabled;          // #1 Safety/Camera/Ice LED Alerts
    bool                 led_nav_cues_enabled;        // #1 Navigation Turn LED Cues
    bool                 led_status_cues_enabled;     // #1 Upload/Spotify/Batt LED Pulses
    bool                 led_shift_light_enabled;     // #1 Shift Light Sub-Toggle (STRICT Default OFF)
    bool                 auto_reverse_hud_enabled;    // #3 Auto-Reverse Trajectory HUD (Default ON)
    bool                 stealth_blackout_enabled;    // #4 Stealth Night Blackout (Default OFF)
    bool                 stealth_auto_prompt_enabled; // #4 Time/Sunset/Headlight Prompt (Default OFF)
    bool                 trip_summary_enabled;        // #8 Ignition-OFF Trip Summary (Default OFF)
    bool                 last_parked_pin_enabled;     // #8 Auto Last Parked GPS Pin (Default OFF)
    bool                 startup_trip_prompt_enabled; // V3.15 Startup Trip Selector Prompt (Default OFF)
    bool                 live_weather_enabled;        // #11 Open-Meteo Weather Fusion (Default OFF)
    bool                 tactile_clicks_enabled;      // #12 FL Tactile Button Clicks (Default OFF)
    bool                 touch_lock_enabled;          // #12 Touch Lock (Default OFF)

    // v3.2_Bluetooth Phone Audio & Calls (STRICT DEFAULTS: BOTH OFF)
    bool                 bt_audio_enabled;            // A2DP phone music -> 3DS AUX out
    bool                 bt_calls_enabled;            // HFP calls + Caller ID modal
    uint8_t              bt_mic_mode;                 // 0:3DS Mic A, 1:ESP-I2S Mic B, 2:Phone Mic C

    // Connection configuration
    char wifi_ssid[32];
    char target_ip[32];
    uint16_t target_port;
} layout_config_t;

void layout_init(void);
void layout_reset_defaults(void);
void layout_apply_to_subsystems(void);
bool layout_load_from_sd(void);
bool layout_save_to_sd(void);
void layout_request_save_debounced(void);
void layout_flush_pending_save(bool force);

layout_config_t* layout_get_current(void);
void layout_set_style(layout_style_id_t style);
void layout_cycle_style(void);
void layout_cycle_style_dir(int delta);
void layout_cycle_split_left(void);
void layout_cycle_split_right(void);
const char* layout_get_split_pane_name(split_pane_module_t mod);
void layout_toggle_gravel_gui(void);
void layout_toggle_stereo_3d_depth(void);
void layout_toggle_driver_alerts_front_left(void);
void layout_set_slot_pid(int slot, obd_pid_id_t pid);
const char* layout_get_style_name(layout_style_id_t style);

// Scaling controls
void layout_adjust_gauge_scale(float delta);
void layout_adjust_text_scale(float delta);
void layout_adjust_model_scale(float delta);
void layout_adjust_shift_scale(float delta);
void layout_adjust_map_scale(float delta);

// QR Serialization / Deserialization
bool layout_export_qr_string(char* out_buf, size_t buf_len);
bool layout_import_qr_string(const char* in_str);

#ifdef __cplusplus
}
#endif

#endif // LAYOUT_MANAGER_H
