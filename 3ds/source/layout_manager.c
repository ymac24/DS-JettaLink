#include "layout_manager.h"
#include "speed_limit.h"
#include "powertrain_health.h"
#include "brake_thermal.h"
#include "audio_player.h"
#include "sound_synth.h"
#include "navigation.h"
#include "env_grade_advisor.h"
#include "controls_manager.h"
#include "dead_reckoning.h"
#include "battery_monitor.h"
#include "day_night_adapter.h"
#include "config_sync_server.h"
#include "power_manager.h"
#include "media_bridge.h"
#include "led_alerts.h"
#include "reverse_hud.h"
#include "trip_summary.h"
#include "bt_bridge.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CONFIG_PATH "sdmc:/3ds/jetta_telemetry_v3_2_bluetooth/layout.cfg"

static layout_config_t s_config;
static bool            s_save_pending = false;
static u64             s_last_dirty_ms = 0;

static const char* s_split_pane_names[SPLIT_PANE_COUNT] = {
    "Nav Map",
    "RPM/Spd Dials",
    "Grade & 09G Gear",
    "07K/09G Diag",
    "Ice & Safety",
    "Jukebox Media",
    "3D Chassis",
    "G-Force Radar"
};

static const char* s_style_names[LAYOUT_COUNT] = {
    "Classic Dual Dial",
    "Quad Digital Cards",
    "Track Race Sweep",
    "Diagnostic Grid",
    "3D Jetta & Mii Cockpit",
    "Dynamics & G-Radar",
    "07K 5-Cyl Pentagram",
    "09G Transmission HUD",
    "Full Satellite Map",
    "Split Nav & Cluster",
    "SD Jukebox Player",
    "Camera & Tire Radar",
    "Hypermiling Guy Coach",
    "Maintenance Tracker"
};

void layout_reset_defaults(void) {
    memset(&s_config, 0, sizeof(layout_config_t));
    s_config.style = LAYOUT_DUAL_DIAL;
    s_config.theme = THEME_VW_INDIGO;
    s_config.units = UNITS_IMPERIAL;
    s_config.conn_mode = CONN_MODE_ESP32_BRIDGE;

    // Default gauge slot assignments
    s_config.slot_pids[0] = PID_COOLANT_TEMP;
    s_config.slot_pids[1] = PID_ATF_TEMP;
    s_config.slot_pids[2] = PID_OIL_TEMP;
    s_config.slot_pids[3] = PID_BRAKE_PRESSURE;
    s_config.slot_pids[4] = PID_MAP_BOOST;
    s_config.slot_pids[5] = PID_CALCULATED_TORQUE;
    s_config.slot_pids[6] = PID_ECU_VOLTAGE;
    s_config.slot_pids[7] = PID_FUEL_LEVEL;

    // Graphic scale defaults (1.0 = 100%)
    s_config.gauge_scale     = 1.0f;
    s_config.tile_scale      = 1.0f;
    s_config.text_scale      = 1.0f;
    s_config.model_3d_scale  = 1.0f;
    s_config.shift_bar_scale = 1.0f;
    s_config.map_scale       = 1.0f;

    // Pro V2.3 Safety & Fuel Coach Defaults
    s_config.camera_alerts_enabled = true;
    s_config.tire_monitor_enabled = false;      // STRICT DEFAULT OFF
    s_config.hypermiling_guy_enabled = false;   // STRICT DEFAULT OFF
    s_config.gas_price_per_gal = 3.89f;

    // Mii Co-Pilot Defaults
    s_config.mii_mode = MII_MODE_INSIDE_CAR;
    s_config.mii_behavior_mask = MII_BEHAVIOR_ALL;

    // Sound Synthesizer Defaults
    s_config.synth_master_enabled = true;
    s_config.synth_tone_mode = (uint8_t)TONE_AUDI_GROUP_B_5CYL;
    s_config.synth_turbo_bov = true;
    s_config.synth_overrun_pops = true;
    s_config.synth_upshift_fart = true;
    s_config.synth_supercharger = false;
    s_config.synth_wastegate_flutter = true;
    s_config.synth_dogbox_gear_whine = false;
    s_config.synth_anti_lag_shotgun = false;
    s_config.synth_tire_scrub_squeal = true;
    s_config.synth_touge_speed_chime = false;
    s_config.synth_volume = 0.85f;

    // Waze Speed Limit Defaults
    s_config.speed_limit_enabled = true;
    s_config.speed_limit_source = 0; // Auto
    s_config.manual_speed_limit = 45;

    // Pro V2.3 Powertrain Diagnostics, Brake Physics, Ducking & Corner Advisory Defaults
    s_config.shift_analyzer_enabled  = true;
    s_config.carbon_check_enabled    = true;
    s_config.octane_meter_enabled    = true;
    s_config.cold_protection_enabled = true;
    s_config.brake_thermal_enabled   = true;
    s_config.audio_ducking_enabled   = true;
    s_config.corner_advisory_enabled = true;

    // Pro V2.4 Accessibility & Voice Prompts Defaults
    s_config.voice_prompts_enabled       = true;
    s_config.nav_verbosity               = NAV_VERBOSITY_DETAILED;
    s_config.turn_speed_enabled          = true;
    s_config.accessibility_high_contrast = true;

    // Pro V2.4 C.1, C.2, D.1, D.2, D.4 & Front-Left Driver Alerts Defaults
    s_config.black_ice_enabled             = true;
    s_config.grade_advisor_enabled         = true;
    s_config.stereo_3d_depth_enabled       = true;
    s_config.gravel_gui_enabled            = false; // STRICT OPTION: Default OFF
    s_config.driver_alerts_front_left_only = true;  // Strictly Front Left (LHD Driver Seat)
    s_config.split_left_pane               = SPLIT_PANE_NAV_MAP;
    s_config.split_right_pane              = SPLIT_PANE_TELEMETRY_DIALS;

    // Pro V2.4 Headroom Features
    s_config.dead_reckoning_enabled        = true;
    s_config.battery_monitor_enabled       = true;
    s_config.perspective_3d_map_enabled    = false; // Option: Default 2D top-down
    s_config.speed_auto_zoom_enabled       = true;  // Option: Auto-zoom with speed
    s_config.auto_day_night_enabled        = false; // Opt-in so manual theme isn't overridden
    s_config.auto_day_theme                = THEME_VW_INDIGO;
    s_config.auto_night_theme              = THEME_STEALTH_OLED_RED;
    s_config.config_sync_server_enabled    = false; // STRICT OPTION: Default OFF
    s_config.config_sync_server_persist    = false; // STRICT OPTION: Default OFF

    // Pro V2.5 Hardware Profile & Persistent Power Saver
    s_config.hw_model_selected             = false; // Prompt Old vs New 3DS on first init
    s_config.hw_model                      = 1;     // 0=Old 3DS, 1=New 3DS
    s_config.power_saver_enabled           = false;
    s_config.bottom_half_rate_enabled      = false;

    // Pro V3.0 Connected Media Bridge (STRICT DEFAULTS: BOTH OFF)
    s_config.music_receiver_enabled        = false; // Option 1: Wireless SD Upload OFF by default
    s_config.spotify_remote_enabled        = false; // Option 2: Official Spotify Remote OFF by default
    s_config.media_source_mode             = (uint8_t)MEDIA_SOURCE_AUTO;

    // Pro V3.1 QoL Features (All OFF by default EXCEPT #3 Auto-Reverse HUD ON by default)
    s_config.led_master_enabled            = false;
    s_config.led_alerts_enabled            = true;
    s_config.led_nav_cues_enabled          = true;
    s_config.led_status_cues_enabled       = true;
    s_config.led_shift_light_enabled       = false; // STRICT DEFAULT OFF
    s_config.auto_reverse_hud_enabled      = true;  // User choice #3: ON by default, persistent
    s_config.stealth_blackout_enabled      = false;
    s_config.stealth_auto_prompt_enabled   = false;
    s_config.trip_summary_enabled          = false;
    s_config.last_parked_pin_enabled       = false;
    s_config.startup_trip_prompt_enabled   = false;
    s_config.live_weather_enabled          = false;
    s_config.tactile_clicks_enabled        = false;
    s_config.touch_lock_enabled            = false;

    // v3.2_Bluetooth Phone Audio & Calls (STRICT DEFAULTS: BOTH OFF)
    s_config.bt_audio_enabled              = false;
    s_config.bt_calls_enabled              = false;
    s_config.bt_mic_mode                   = (uint8_t)BT_MIC_3DS;

    strncpy(s_config.wifi_ssid, "VW_JETTA_CAN", 31);
    strncpy(s_config.target_ip, "192.168.4.1", 31);
    s_config.target_port = 35000;
}

void layout_apply_to_subsystems(void) {
    // Propagate loaded config to live subsystems
    g_safety.camera_alerts_enabled = s_config.camera_alerts_enabled;
    g_safety.tire_monitor.enabled  = s_config.tire_monitor_enabled;
    g_fuel_coach.coach_enabled     = s_config.hypermiling_guy_enabled;
    g_fuel_coach.gas_price_per_gal = s_config.gas_price_per_gal;
    g_mii.mode                     = s_config.mii_mode;
    g_mii.behavior_mask            = s_config.mii_behavior_mask;
    
    g_synth.enabled                = s_config.synth_master_enabled;
    g_synth.tone_mode              = (synth_tone_profile_t)s_config.synth_tone_mode;
    g_synth.layer_turbo_bov        = s_config.synth_turbo_bov;
    g_synth.layer_overrun_pops     = s_config.synth_overrun_pops;
    g_synth.layer_upshift_fart     = s_config.synth_upshift_fart;
    g_synth.layer_supercharger     = s_config.synth_supercharger;
    g_synth.layer_wastegate_flutter= s_config.synth_wastegate_flutter;
    g_synth.layer_dogbox_gear_whine= s_config.synth_dogbox_gear_whine;
    g_synth.layer_anti_lag_shotgun = s_config.synth_anti_lag_shotgun;
    g_synth.layer_tire_scrub_squeal= s_config.synth_tire_scrub_squeal;
    g_synth.layer_touge_speed_chime= s_config.synth_touge_speed_chime;
    g_synth.master_volume          = s_config.synth_volume;

    g_speed_limit.enabled          = s_config.speed_limit_enabled;
    g_speed_limit.source_mode      = (speed_limit_source_t)s_config.speed_limit_source;
    if (s_config.speed_limit_source == 1) {
        g_speed_limit.posted_limit_mph = s_config.manual_speed_limit;
    }

    powertrain_health_set_shift_analyzer_enabled(s_config.shift_analyzer_enabled);
    powertrain_health_set_carbon_check_enabled(s_config.carbon_check_enabled);
    powertrain_health_set_octane_meter_enabled(s_config.octane_meter_enabled);
    powertrain_health_set_cold_protection_enabled(s_config.cold_protection_enabled);
    brake_thermal_set_enabled(s_config.brake_thermal_enabled);
    audio_set_ducking_enabled(s_config.audio_ducking_enabled);
    nav_set_corner_advisory_enabled(s_config.corner_advisory_enabled);
    nav_set_voice_prompts_enabled(s_config.voice_prompts_enabled);
    nav_set_verbosity(s_config.nav_verbosity);
    nav_set_turn_speed_advisory_enabled(s_config.turn_speed_enabled);
    nav_set_accessibility_contrast(s_config.accessibility_high_contrast);

    env_set_black_ice_enabled(s_config.black_ice_enabled);
    env_set_grade_advisor_enabled(s_config.grade_advisor_enabled);
    synth_set_driver_alerts_front_left_only(s_config.driver_alerts_front_left_only);
    audio_set_driver_front_left_only(s_config.driver_alerts_front_left_only);

    // Apply Pro V2.4 Headroom Features
    dead_reckoning_set_enabled(s_config.dead_reckoning_enabled);
    battery_monitor_set_enabled(s_config.battery_monitor_enabled);
    nav_set_perspective_3d_map_enabled(s_config.perspective_3d_map_enabled);
    nav_set_speed_auto_zoom_enabled(s_config.speed_auto_zoom_enabled);
    day_night_set_enabled(s_config.auto_day_night_enabled);
    day_night_set_day_theme(s_config.auto_day_theme);
    day_night_set_night_theme(s_config.auto_night_theme);
    config_sync_set_persist_enabled(s_config.config_sync_server_persist);
    config_sync_set_enabled(s_config.config_sync_server_enabled);

    // Apply Pro V3.0 Connected Media Bridge & Pro V3.1 QoL Subsystems
    media_bridge_set_source_mode((media_source_mode_t)s_config.media_source_mode);
    media_bridge_set_music_receiver_enabled(s_config.music_receiver_enabled);
    media_bridge_set_spotify_remote_enabled(s_config.spotify_remote_enabled);
    media_bridge_set_live_weather_enabled(s_config.live_weather_enabled);

    led_alerts_set_alerts_enabled(s_config.led_alerts_enabled);
    led_alerts_set_nav_cues_enabled(s_config.led_nav_cues_enabled);
    led_alerts_set_status_cues_enabled(s_config.led_status_cues_enabled);
    led_alerts_set_shift_light_enabled(s_config.led_shift_light_enabled);
    led_alerts_set_master_enabled(s_config.led_master_enabled);

    reverse_hud_set_enabled(s_config.auto_reverse_hud_enabled);
    day_night_set_stealth_enabled(s_config.stealth_blackout_enabled);
    day_night_set_stealth_auto_prompt_enabled(s_config.stealth_auto_prompt_enabled);
    trip_summary_set_enabled(s_config.trip_summary_enabled);
    trip_summary_set_parked_pin_enabled(s_config.last_parked_pin_enabled);
    trip_summary_set_startup_prompt_enabled(s_config.startup_trip_prompt_enabled);
    synth_set_tactile_clicks_enabled(s_config.tactile_clicks_enabled);
    controls_set_touch_lock(s_config.touch_lock_enabled);
    bt_bridge_set_mic_mode((bt_mic_mode_t)s_config.bt_mic_mode);
    bt_bridge_set_audio_enabled(s_config.bt_audio_enabled);
    bt_bridge_set_calls_enabled(s_config.bt_calls_enabled);

    theme_set(s_config.theme);
}

void layout_init(void) {
    layout_reset_defaults();
    layout_load_from_sd();
    layout_apply_to_subsystems();
}

layout_config_t* layout_get_current(void) {
    return &s_config;
}

void layout_set_style(layout_style_id_t style) {
    if (style >= 0 && style < LAYOUT_COUNT) {
        s_config.style = style;
    }
}

void layout_cycle_style(void) {
    s_config.style = (layout_style_id_t)((s_config.style + 1) % LAYOUT_COUNT);
}

void layout_cycle_style_dir(int delta) {
    int next = ((int)s_config.style + delta + LAYOUT_COUNT) % LAYOUT_COUNT;
    s_config.style = (layout_style_id_t)next;
}

void layout_cycle_split_left(void) {
    s_config.split_left_pane = (split_pane_module_t)((s_config.split_left_pane + 1) % SPLIT_PANE_COUNT);
}

void layout_cycle_split_right(void) {
    s_config.split_right_pane = (split_pane_module_t)((s_config.split_right_pane + 1) % SPLIT_PANE_COUNT);
}

const char* layout_get_split_pane_name(split_pane_module_t mod) {
    if (mod >= 0 && mod < SPLIT_PANE_COUNT) {
        return s_split_pane_names[mod];
    }
    return "Nav Map";
}

void layout_toggle_gravel_gui(void) {
    s_config.gravel_gui_enabled = !s_config.gravel_gui_enabled;
}

void layout_toggle_stereo_3d_depth(void) {
    s_config.stereo_3d_depth_enabled = !s_config.stereo_3d_depth_enabled;
}

void layout_toggle_driver_alerts_front_left(void) {
    s_config.driver_alerts_front_left_only = !s_config.driver_alerts_front_left_only;
    synth_set_driver_alerts_front_left_only(s_config.driver_alerts_front_left_only);
    audio_set_driver_front_left_only(s_config.driver_alerts_front_left_only);
}

void layout_set_slot_pid(int slot, obd_pid_id_t pid) {
    if (slot >= 0 && slot < MAX_GAUGE_SLOTS) {
        s_config.slot_pids[slot] = pid;
    }
}

const char* layout_get_style_name(layout_style_id_t style) {
    if (style >= 0 && style < LAYOUT_COUNT) {
        return s_style_names[style];
    }
    return "Unknown Layout";
}

void layout_adjust_gauge_scale(float delta) {
    s_config.gauge_scale += delta;
    if (s_config.gauge_scale < 0.5f) s_config.gauge_scale = 0.5f;
    if (s_config.gauge_scale > 1.5f) s_config.gauge_scale = 1.5f;
}

void layout_adjust_text_scale(float delta) {
    s_config.text_scale += delta;
    if (s_config.text_scale < 0.6f) s_config.text_scale = 0.6f;
    if (s_config.text_scale > 1.4f) s_config.text_scale = 1.4f;
}

void layout_adjust_model_scale(float delta) {
    s_config.model_3d_scale += delta;
    if (s_config.model_3d_scale < 0.5f) s_config.model_3d_scale = 0.5f;
    if (s_config.model_3d_scale > 2.0f) s_config.model_3d_scale = 2.0f;
}

void layout_adjust_shift_scale(float delta) {
    s_config.shift_bar_scale += delta;
    if (s_config.shift_bar_scale < 0.5f) s_config.shift_bar_scale = 0.5f;
    if (s_config.shift_bar_scale > 1.5f) s_config.shift_bar_scale = 1.5f;
}

void layout_adjust_map_scale(float delta) {
    s_config.map_scale += delta;
    if (s_config.map_scale < 0.5f) s_config.map_scale = 0.5f;
    if (s_config.map_scale > 1.5f) s_config.map_scale = 1.5f;
}

bool layout_load_from_sd(void) {
    FILE* f = fopen(CONFIG_PATH, "r");
    if (!f) return false;

    char line[128];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n') continue;

        int ival = 0;
        float fval = 0.0f;
        char sval[32];

        if (sscanf(line, "style=%d", &ival) == 1) s_config.style = (layout_style_id_t)ival;
        else if (sscanf(line, "theme=%d", &ival) == 1) s_config.theme = (dashboard_theme_id_t)ival;
        else if (sscanf(line, "units=%d", &ival) == 1) s_config.units = (units_system_t)ival;
        else if (sscanf(line, "conn_mode=%d", &ival) == 1) s_config.conn_mode = (connection_mode_t)ival;
        else if (sscanf(line, "gauge_scale=%f", &fval) == 1) s_config.gauge_scale = fval;
        else if (sscanf(line, "tile_scale=%f", &fval) == 1) s_config.tile_scale = fval;
        else if (sscanf(line, "text_scale=%f", &fval) == 1) s_config.text_scale = fval;
        else if (sscanf(line, "model_scale=%f", &fval) == 1) s_config.model_3d_scale = fval;
        else if (sscanf(line, "shift_scale=%f", &fval) == 1) s_config.shift_bar_scale = fval;
        else if (sscanf(line, "map_scale=%f", &fval) == 1) s_config.map_scale = fval;
        else if (sscanf(line, "camera_alerts=%d", &ival) == 1) s_config.camera_alerts_enabled = (ival != 0);
        else if (sscanf(line, "tire_monitor=%d", &ival) == 1) s_config.tire_monitor_enabled = (ival != 0);
        else if (sscanf(line, "hypermiling_guy=%d", &ival) == 1) s_config.hypermiling_guy_enabled = (ival != 0);
        else if (sscanf(line, "gas_price=%f", &fval) == 1) s_config.gas_price_per_gal = fval;
        else if (sscanf(line, "mii_mode=%d", &ival) == 1) s_config.mii_mode = (mii_placement_mode_t)ival;
        else if (sscanf(line, "mii_behaviors=%d", &ival) == 1) s_config.mii_behavior_mask = (uint32_t)ival;
        else if (sscanf(line, "synth_master=%d", &ival) == 1) s_config.synth_master_enabled = (ival != 0);
        else if (sscanf(line, "synth_tone=%d", &ival) == 1) s_config.synth_tone_mode = (uint8_t)ival;
        else if (sscanf(line, "synth_bov=%d", &ival) == 1) s_config.synth_turbo_bov = (ival != 0);
        else if (sscanf(line, "synth_pops=%d", &ival) == 1) s_config.synth_overrun_pops = (ival != 0);
        else if (sscanf(line, "synth_shift=%d", &ival) == 1) s_config.synth_upshift_fart = (ival != 0);
        else if (sscanf(line, "synth_super=%d", &ival) == 1) s_config.synth_supercharger = (ival != 0);
        else if (sscanf(line, "synth_flutter=%d", &ival) == 1) s_config.synth_wastegate_flutter = (ival != 0);
        else if (sscanf(line, "synth_dogbox=%d", &ival) == 1) s_config.synth_dogbox_gear_whine = (ival != 0);
        else if (sscanf(line, "synth_antilag=%d", &ival) == 1) s_config.synth_anti_lag_shotgun = (ival != 0);
        else if (sscanf(line, "synth_squeal=%d", &ival) == 1) s_config.synth_tire_scrub_squeal = (ival != 0);
        else if (sscanf(line, "synth_touge=%d", &ival) == 1) s_config.synth_touge_speed_chime = (ival != 0);
        else if (sscanf(line, "speed_limit_en=%d", &ival) == 1) s_config.speed_limit_enabled = (ival != 0);
        else if (sscanf(line, "speed_limit_src=%d", &ival) == 1) s_config.speed_limit_source = (uint8_t)ival;
        else if (sscanf(line, "speed_limit_val=%d", &ival) == 1) s_config.manual_speed_limit = ival;
        else if (sscanf(line, "shift_analyzer=%d", &ival) == 1) s_config.shift_analyzer_enabled = (ival != 0);
        else if (sscanf(line, "carbon_check=%d", &ival) == 1) s_config.carbon_check_enabled = (ival != 0);
        else if (sscanf(line, "octane_meter=%d", &ival) == 1) s_config.octane_meter_enabled = (ival != 0);
        else if (sscanf(line, "cold_protect=%d", &ival) == 1) s_config.cold_protection_enabled = (ival != 0);
        else if (sscanf(line, "brake_thermal=%d", &ival) == 1) s_config.brake_thermal_enabled = (ival != 0);
        else if (sscanf(line, "audio_ducking=%d", &ival) == 1) s_config.audio_ducking_enabled = (ival != 0);
        else if (sscanf(line, "corner_advisory=%d", &ival) == 1) s_config.corner_advisory_enabled = (ival != 0);
        else if (sscanf(line, "voice_prompts=%d", &ival) == 1) s_config.voice_prompts_enabled = (ival != 0);
        else if (sscanf(line, "nav_verbosity=%d", &ival) == 1) s_config.nav_verbosity = (nav_verbosity_t)ival;
        else if (sscanf(line, "turn_speed_en=%d", &ival) == 1) s_config.turn_speed_enabled = (ival != 0);
        else if (sscanf(line, "access_contrast=%d", &ival) == 1) s_config.accessibility_high_contrast = (ival != 0);
        else if (sscanf(line, "black_ice_en=%d", &ival) == 1) s_config.black_ice_enabled = (ival != 0);
        else if (sscanf(line, "grade_advisor_en=%d", &ival) == 1) s_config.grade_advisor_enabled = (ival != 0);
        else if (sscanf(line, "stereo_3d_depth=%d", &ival) == 1) s_config.stereo_3d_depth_enabled = (ival != 0);
        else if (sscanf(line, "gravel_gui=%d", &ival) == 1) s_config.gravel_gui_enabled = (ival != 0);
        else if (sscanf(line, "driver_fl_only=%d", &ival) == 1) s_config.driver_alerts_front_left_only = (ival != 0);
        else if (sscanf(line, "split_left_pane=%d", &ival) == 1 && ival >= 0 && ival < SPLIT_PANE_COUNT) s_config.split_left_pane = (split_pane_module_t)ival;
        else if (sscanf(line, "split_right_pane=%d", &ival) == 1 && ival >= 0 && ival < SPLIT_PANE_COUNT) s_config.split_right_pane = (split_pane_module_t)ival;
        else if (sscanf(line, "dead_reck=%d", &ival) == 1) s_config.dead_reckoning_enabled = (ival != 0);
        else if (sscanf(line, "batt_mon=%d", &ival) == 1) s_config.battery_monitor_enabled = (ival != 0);
        else if (sscanf(line, "map_3d_cam=%d", &ival) == 1) s_config.perspective_3d_map_enabled = (ival != 0);
        else if (sscanf(line, "auto_zoom=%d", &ival) == 1) s_config.speed_auto_zoom_enabled = (ival != 0);
        else if (sscanf(line, "auto_day_night=%d", &ival) == 1) s_config.auto_day_night_enabled = (ival != 0);
        else if (sscanf(line, "auto_day_theme=%d", &ival) == 1 && ival >= 0 && ival < THEME_COUNT) s_config.auto_day_theme = (dashboard_theme_id_t)ival;
        else if (sscanf(line, "auto_night_theme=%d", &ival) == 1 && ival >= 0 && ival < THEME_COUNT) s_config.auto_night_theme = (dashboard_theme_id_t)ival;
        else if (sscanf(line, "config_sync_en=%d", &ival) == 1) s_config.config_sync_server_enabled = (ival != 0);
        else if (sscanf(line, "config_sync_persist=%d", &ival) == 1) s_config.config_sync_server_persist = (ival != 0);
        else if (sscanf(line, "hw_selected=%d", &ival) == 1) s_config.hw_model_selected = (ival != 0);
        else if (sscanf(line, "hw_model=%d", &ival) == 1) s_config.hw_model = (uint8_t)((ival == 0) ? 0 : 1);
        else if (sscanf(line, "power_saver=%d", &ival) == 1) s_config.power_saver_enabled = (ival != 0);
        else if (sscanf(line, "btm_half_rate=%d", &ival) == 1) s_config.bottom_half_rate_enabled = (ival != 0);
        else if (sscanf(line, "music_rx_en=%d", &ival) == 1) s_config.music_receiver_enabled = (ival != 0);
        else if (sscanf(line, "spotify_rem_en=%d", &ival) == 1) s_config.spotify_remote_enabled = (ival != 0);
        else if (sscanf(line, "media_src_mode=%d", &ival) == 1 && ival >= 0 && ival < MEDIA_SOURCE_COUNT) s_config.media_source_mode = (uint8_t)ival;
        else if (sscanf(line, "led_master=%d", &ival) == 1) s_config.led_master_enabled = (ival != 0);
        else if (sscanf(line, "led_alerts=%d", &ival) == 1) s_config.led_alerts_enabled = (ival != 0);
        else if (sscanf(line, "led_nav=%d", &ival) == 1) s_config.led_nav_cues_enabled = (ival != 0);
        else if (sscanf(line, "led_status=%d", &ival) == 1) s_config.led_status_cues_enabled = (ival != 0);
        else if (sscanf(line, "led_shift=%d", &ival) == 1) s_config.led_shift_light_enabled = (ival != 0);
        else if (sscanf(line, "auto_rev_hud=%d", &ival) == 1) s_config.auto_reverse_hud_enabled = (ival != 0);
        else if (sscanf(line, "stealth_night=%d", &ival) == 1) s_config.stealth_blackout_enabled = (ival != 0);
        else if (sscanf(line, "stealth_prompt=%d", &ival) == 1) s_config.stealth_auto_prompt_enabled = (ival != 0);
        else if (sscanf(line, "trip_summary=%d", &ival) == 1) s_config.trip_summary_enabled = (ival != 0);
        else if (sscanf(line, "parked_pin=%d", &ival) == 1) s_config.last_parked_pin_enabled = (ival != 0);
        else if (sscanf(line, "startup_trip_prompt=%d", &ival) == 1) s_config.startup_trip_prompt_enabled = (ival != 0);
        else if (sscanf(line, "live_weather=%d", &ival) == 1) s_config.live_weather_enabled = (ival != 0);
        else if (sscanf(line, "tactile_clicks=%d", &ival) == 1) s_config.tactile_clicks_enabled = (ival != 0);
        else if (sscanf(line, "touch_lock=%d", &ival) == 1) s_config.touch_lock_enabled = (ival != 0);
        else if (sscanf(line, "bt_audio_en=%d", &ival) == 1) s_config.bt_audio_enabled = (ival != 0);
        else if (sscanf(line, "bt_calls_en=%d", &ival) == 1) s_config.bt_calls_enabled = (ival != 0);
        else if (sscanf(line, "bt_mic_mode=%d", &ival) == 1 && ival >= 0 && ival < BT_MIC_COUNT) s_config.bt_mic_mode = (uint8_t)ival;
        else if (sscanf(line, "synth_volume=%f", &fval) == 1) s_config.synth_volume = fval;
        else if (sscanf(line, "target_ip=%31s", sval) == 1) strncpy(s_config.target_ip, sval, 31);
        else if (sscanf(line, "target_port=%d", &ival) == 1) s_config.target_port = (uint16_t)ival;
    }

    // Strict persistence guard: Config Sync Server remains OFF on boot unless persist=true
    if (!s_config.config_sync_server_persist) {
        s_config.config_sync_server_enabled = false;
    }

    fclose(f);
    return true;
}

bool layout_save_to_sd(void) {
    FILE* f = fopen(CONFIG_PATH, "w");
    if (!f) return false;

    // Synchronize latest live states before saving
    s_config.camera_alerts_enabled   = g_safety.camera_alerts_enabled;
    s_config.tire_monitor_enabled    = g_safety.tire_monitor.enabled;
    s_config.hypermiling_guy_enabled = g_fuel_coach.coach_enabled;
    s_config.gas_price_per_gal       = g_fuel_coach.gas_price_per_gal;
    s_config.mii_mode                = g_mii.mode;
    s_config.mii_behavior_mask       = g_mii.behavior_mask;
    s_config.synth_master_enabled    = g_synth.enabled;
    s_config.synth_tone_mode         = (uint8_t)g_synth.tone_mode;
    s_config.synth_turbo_bov         = g_synth.layer_turbo_bov;
    s_config.synth_overrun_pops      = g_synth.layer_overrun_pops;
    s_config.synth_upshift_fart      = g_synth.layer_upshift_fart;
    s_config.synth_supercharger      = g_synth.layer_supercharger;
    s_config.synth_wastegate_flutter = g_synth.layer_wastegate_flutter;
    s_config.synth_dogbox_gear_whine = g_synth.layer_dogbox_gear_whine;
    s_config.synth_anti_lag_shotgun  = g_synth.layer_anti_lag_shotgun;
    s_config.synth_tire_scrub_squeal = g_synth.layer_tire_scrub_squeal;
    s_config.synth_touge_speed_chime = g_synth.layer_touge_speed_chime;
    s_config.synth_volume            = g_synth.master_volume;
    s_config.speed_limit_enabled     = g_speed_limit.enabled;
    s_config.speed_limit_source      = (uint8_t)g_speed_limit.source_mode;
    s_config.manual_speed_limit      = g_speed_limit.posted_limit_mph;
    s_config.shift_analyzer_enabled  = g_powertrain.shift_analyzer_enabled;
    s_config.carbon_check_enabled    = g_powertrain.carbon_check_enabled;
    s_config.octane_meter_enabled    = g_powertrain.octane_meter_enabled;
    s_config.cold_protection_enabled = g_powertrain.cold_protection_enabled;
    s_config.brake_thermal_enabled   = g_brake_thermal.enabled;
    s_config.audio_ducking_enabled   = audio_is_ducking_enabled();
    s_config.corner_advisory_enabled = g_nav.corner_advisory_enabled;
    s_config.voice_prompts_enabled   = g_nav.voice_prompts_enabled;
    s_config.nav_verbosity           = nav_get_verbosity();
    s_config.turn_speed_enabled      = nav_is_turn_speed_advisory_enabled();
    s_config.accessibility_high_contrast = g_nav.accessibility_high_contrast;
    s_config.black_ice_enabled       = env_is_black_ice_enabled();
    s_config.grade_advisor_enabled   = env_is_grade_advisor_enabled();
    s_config.driver_alerts_front_left_only = synth_is_driver_alerts_front_left_only();
    s_config.dead_reckoning_enabled     = dead_reckoning_is_enabled();
    s_config.battery_monitor_enabled    = battery_monitor_is_enabled();
    s_config.perspective_3d_map_enabled = nav_is_perspective_3d_map_enabled();
    s_config.speed_auto_zoom_enabled    = nav_is_speed_auto_zoom_enabled();
    s_config.auto_day_night_enabled     = day_night_is_enabled();
    s_config.auto_day_theme             = day_night_get_day_theme();
    s_config.auto_night_theme           = day_night_get_night_theme();
    s_config.config_sync_server_persist = config_sync_is_persist_enabled();
    s_config.config_sync_server_enabled = (s_config.config_sync_server_persist && config_sync_is_enabled());
    s_config.power_saver_enabled        = power_saver_is_enabled();
    s_config.music_receiver_enabled     = media_bridge_is_music_receiver_enabled();
    s_config.spotify_remote_enabled     = media_bridge_is_spotify_remote_enabled();
    s_config.media_source_mode          = (uint8_t)g_media_bridge.source_mode;
    s_config.led_master_enabled         = led_alerts_is_master_enabled();
    s_config.led_alerts_enabled         = g_led_alerts.alerts_enabled;
    s_config.led_nav_cues_enabled       = g_led_alerts.nav_cues_enabled;
    s_config.led_status_cues_enabled    = g_led_alerts.status_cues_enabled;
    s_config.led_shift_light_enabled    = led_alerts_is_shift_light_enabled();
    s_config.auto_reverse_hud_enabled   = reverse_hud_is_enabled();
    s_config.stealth_blackout_enabled   = day_night_is_stealth_enabled();
    s_config.stealth_auto_prompt_enabled= day_night_is_stealth_auto_prompt_enabled();
    s_config.trip_summary_enabled       = trip_summary_is_enabled();
    s_config.last_parked_pin_enabled    = trip_summary_is_parked_pin_enabled();
    s_config.startup_trip_prompt_enabled= trip_summary_is_startup_prompt_enabled();
    s_config.live_weather_enabled       = media_bridge_is_live_weather_enabled();
    s_config.tactile_clicks_enabled     = synth_is_tactile_clicks_enabled();
    s_config.touch_lock_enabled         = controls_is_touch_locked();
    s_config.bt_audio_enabled           = bt_bridge_is_audio_enabled();
    s_config.bt_calls_enabled           = bt_bridge_is_calls_enabled();
    s_config.bt_mic_mode                = (uint8_t)bt_bridge_get_mic_mode();
    s_config.theme                   = theme_get_current();

    fprintf(f, "# Jetta 3DS Telemetry v3.2_Bluetooth Configuration\n");
    fprintf(f, "style=%d\n", s_config.style);
    fprintf(f, "theme=%d\n", s_config.theme);
    fprintf(f, "units=%d\n", s_config.units);
    fprintf(f, "conn_mode=%d\n", s_config.conn_mode);
    fprintf(f, "gauge_scale=%.2f\n", s_config.gauge_scale);
    fprintf(f, "tile_scale=%.2f\n", s_config.tile_scale);
    fprintf(f, "text_scale=%.2f\n", s_config.text_scale);
    fprintf(f, "model_scale=%.2f\n", s_config.model_3d_scale);
    fprintf(f, "shift_scale=%.2f\n", s_config.shift_bar_scale);
    fprintf(f, "map_scale=%.2f\n", s_config.map_scale);
    fprintf(f, "camera_alerts=%d\n", s_config.camera_alerts_enabled ? 1 : 0);
    fprintf(f, "tire_monitor=%d\n", s_config.tire_monitor_enabled ? 1 : 0);
    fprintf(f, "hypermiling_guy=%d\n", s_config.hypermiling_guy_enabled ? 1 : 0);
    fprintf(f, "gas_price=%.2f\n", s_config.gas_price_per_gal);
    fprintf(f, "mii_mode=%d\n", (int)s_config.mii_mode);
    fprintf(f, "mii_behaviors=%lu\n", (unsigned long)s_config.mii_behavior_mask);
    fprintf(f, "synth_master=%d\n", s_config.synth_master_enabled ? 1 : 0);
    fprintf(f, "synth_tone=%d\n", s_config.synth_tone_mode);
    fprintf(f, "synth_bov=%d\n", s_config.synth_turbo_bov ? 1 : 0);
    fprintf(f, "synth_pops=%d\n", s_config.synth_overrun_pops ? 1 : 0);
    fprintf(f, "synth_shift=%d\n", s_config.synth_upshift_fart ? 1 : 0);
    fprintf(f, "synth_super=%d\n", s_config.synth_supercharger ? 1 : 0);
    fprintf(f, "synth_flutter=%d\n", s_config.synth_wastegate_flutter ? 1 : 0);
    fprintf(f, "synth_dogbox=%d\n", s_config.synth_dogbox_gear_whine ? 1 : 0);
    fprintf(f, "synth_antilag=%d\n", s_config.synth_anti_lag_shotgun ? 1 : 0);
    fprintf(f, "synth_squeal=%d\n", s_config.synth_tire_scrub_squeal ? 1 : 0);
    fprintf(f, "synth_touge=%d\n", s_config.synth_touge_speed_chime ? 1 : 0);
    fprintf(f, "speed_limit_en=%d\n", s_config.speed_limit_enabled ? 1 : 0);
    fprintf(f, "speed_limit_src=%d\n", s_config.speed_limit_source);
    fprintf(f, "speed_limit_val=%d\n", s_config.manual_speed_limit);
    fprintf(f, "shift_analyzer=%d\n", s_config.shift_analyzer_enabled ? 1 : 0);
    fprintf(f, "carbon_check=%d\n", s_config.carbon_check_enabled ? 1 : 0);
    fprintf(f, "octane_meter=%d\n", s_config.octane_meter_enabled ? 1 : 0);
    fprintf(f, "cold_protect=%d\n", s_config.cold_protection_enabled ? 1 : 0);
    fprintf(f, "brake_thermal=%d\n", s_config.brake_thermal_enabled ? 1 : 0);
    fprintf(f, "audio_ducking=%d\n", s_config.audio_ducking_enabled ? 1 : 0);
    fprintf(f, "corner_advisory=%d\n", s_config.corner_advisory_enabled ? 1 : 0);
    fprintf(f, "voice_prompts=%d\n", s_config.voice_prompts_enabled ? 1 : 0);
    fprintf(f, "nav_verbosity=%d\n", (int)s_config.nav_verbosity);
    fprintf(f, "turn_speed_en=%d\n", s_config.turn_speed_enabled ? 1 : 0);
    fprintf(f, "access_contrast=%d\n", s_config.accessibility_high_contrast ? 1 : 0);
    fprintf(f, "black_ice_en=%d\n", s_config.black_ice_enabled ? 1 : 0);
    fprintf(f, "grade_advisor_en=%d\n", s_config.grade_advisor_enabled ? 1 : 0);
    fprintf(f, "stereo_3d_depth=%d\n", s_config.stereo_3d_depth_enabled ? 1 : 0);
    fprintf(f, "gravel_gui=%d\n", s_config.gravel_gui_enabled ? 1 : 0);
    fprintf(f, "driver_fl_only=%d\n", s_config.driver_alerts_front_left_only ? 1 : 0);
    fprintf(f, "split_left_pane=%d\n", (int)s_config.split_left_pane);
    fprintf(f, "split_right_pane=%d\n", (int)s_config.split_right_pane);
    fprintf(f, "dead_reck=%d\n", s_config.dead_reckoning_enabled ? 1 : 0);
    fprintf(f, "batt_mon=%d\n", s_config.battery_monitor_enabled ? 1 : 0);
    fprintf(f, "map_3d_cam=%d\n", s_config.perspective_3d_map_enabled ? 1 : 0);
    fprintf(f, "auto_zoom=%d\n", s_config.speed_auto_zoom_enabled ? 1 : 0);
    fprintf(f, "auto_day_night=%d\n", s_config.auto_day_night_enabled ? 1 : 0);
    fprintf(f, "auto_day_theme=%d\n", (int)s_config.auto_day_theme);
    fprintf(f, "auto_night_theme=%d\n", (int)s_config.auto_night_theme);
    fprintf(f, "config_sync_persist=%d\n", s_config.config_sync_server_persist ? 1 : 0);
    fprintf(f, "config_sync_en=%d\n", (s_config.config_sync_server_persist && s_config.config_sync_server_enabled) ? 1 : 0);
    fprintf(f, "hw_selected=%d\n", s_config.hw_model_selected ? 1 : 0);
    fprintf(f, "hw_model=%d\n", (int)s_config.hw_model);
    fprintf(f, "power_saver=%d\n", s_config.power_saver_enabled ? 1 : 0);
    fprintf(f, "btm_half_rate=%d\n", s_config.bottom_half_rate_enabled ? 1 : 0);
    fprintf(f, "music_rx_en=%d\n", s_config.music_receiver_enabled ? 1 : 0);
    fprintf(f, "spotify_rem_en=%d\n", s_config.spotify_remote_enabled ? 1 : 0);
    fprintf(f, "media_src_mode=%d\n", (int)s_config.media_source_mode);
    fprintf(f, "led_master=%d\n", s_config.led_master_enabled ? 1 : 0);
    fprintf(f, "led_alerts=%d\n", s_config.led_alerts_enabled ? 1 : 0);
    fprintf(f, "led_nav=%d\n", s_config.led_nav_cues_enabled ? 1 : 0);
    fprintf(f, "led_status=%d\n", s_config.led_status_cues_enabled ? 1 : 0);
    fprintf(f, "led_shift=%d\n", s_config.led_shift_light_enabled ? 1 : 0);
    fprintf(f, "auto_rev_hud=%d\n", s_config.auto_reverse_hud_enabled ? 1 : 0);
    fprintf(f, "stealth_night=%d\n", s_config.stealth_blackout_enabled ? 1 : 0);
    fprintf(f, "stealth_prompt=%d\n", s_config.stealth_auto_prompt_enabled ? 1 : 0);
    fprintf(f, "trip_summary=%d\n", s_config.trip_summary_enabled ? 1 : 0);
    fprintf(f, "parked_pin=%d\n", s_config.last_parked_pin_enabled ? 1 : 0);
    fprintf(f, "startup_trip_prompt=%d\n", s_config.startup_trip_prompt_enabled ? 1 : 0);
    fprintf(f, "live_weather=%d\n", s_config.live_weather_enabled ? 1 : 0);
    fprintf(f, "tactile_clicks=%d\n", s_config.tactile_clicks_enabled ? 1 : 0);
    fprintf(f, "touch_lock=%d\n", s_config.touch_lock_enabled ? 1 : 0);
    fprintf(f, "bt_audio_en=%d\n", s_config.bt_audio_enabled ? 1 : 0);
    fprintf(f, "bt_calls_en=%d\n", s_config.bt_calls_enabled ? 1 : 0);
    fprintf(f, "bt_mic_mode=%d\n", (int)s_config.bt_mic_mode);
    fprintf(f, "synth_volume=%.2f\n", s_config.synth_volume);
    fprintf(f, "target_ip=%s\n", s_config.target_ip);
    fprintf(f, "target_port=%d\n", s_config.target_port);

    fclose(f);
    controls_save_to_sd();
    s_save_pending = false;
    return true;
}

void layout_request_save_debounced(void) {
    s_save_pending = true;
    s_last_dirty_ms = osGetTime();
}

void layout_flush_pending_save(bool force) {
    if (!s_save_pending) return;
    if (force || (osGetTime() - s_last_dirty_ms) >= 1500) {
        layout_save_to_sd();
    }
}

bool layout_export_qr_string(char* out_buf, size_t buf_len) {
    if (!out_buf || buf_len < 64) return false;

    // Synchronize latest live states before generating QR string
    s_config.camera_alerts_enabled   = g_safety.camera_alerts_enabled;
    s_config.tire_monitor_enabled    = g_safety.tire_monitor.enabled;
    s_config.hypermiling_guy_enabled = g_fuel_coach.coach_enabled;
    s_config.gas_price_per_gal       = g_fuel_coach.gas_price_per_gal;
    s_config.mii_mode                = g_mii.mode;
    s_config.mii_behavior_mask       = g_mii.behavior_mask;
    s_config.synth_master_enabled    = g_synth.enabled;
    s_config.synth_tone_mode         = (uint8_t)g_synth.tone_mode;
    s_config.synth_turbo_bov         = g_synth.layer_turbo_bov;
    s_config.synth_overrun_pops      = g_synth.layer_overrun_pops;
    s_config.synth_upshift_fart      = g_synth.layer_upshift_fart;
    s_config.synth_supercharger      = g_synth.layer_supercharger;
    s_config.synth_wastegate_flutter = g_synth.layer_wastegate_flutter;
    s_config.synth_dogbox_gear_whine = g_synth.layer_dogbox_gear_whine;
    s_config.synth_anti_lag_shotgun  = g_synth.layer_anti_lag_shotgun;
    s_config.synth_tire_scrub_squeal = g_synth.layer_tire_scrub_squeal;
    s_config.synth_touge_speed_chime = g_synth.layer_touge_speed_chime;
    s_config.synth_volume            = g_synth.master_volume;
    s_config.speed_limit_enabled     = g_speed_limit.enabled;
    s_config.speed_limit_source      = (uint8_t)g_speed_limit.source_mode;
    s_config.manual_speed_limit      = g_speed_limit.posted_limit_mph;
    s_config.shift_analyzer_enabled  = g_powertrain.shift_analyzer_enabled;
    s_config.carbon_check_enabled    = g_powertrain.carbon_check_enabled;
    s_config.octane_meter_enabled    = g_powertrain.octane_meter_enabled;
    s_config.cold_protection_enabled = g_powertrain.cold_protection_enabled;
    s_config.brake_thermal_enabled   = g_brake_thermal.enabled;
    s_config.audio_ducking_enabled   = audio_is_ducking_enabled();
    s_config.corner_advisory_enabled = g_nav.corner_advisory_enabled;
    s_config.voice_prompts_enabled   = g_nav.voice_prompts_enabled;
    s_config.nav_verbosity           = nav_get_verbosity();
    s_config.turn_speed_enabled      = nav_is_turn_speed_advisory_enabled();
    s_config.accessibility_high_contrast = g_nav.accessibility_high_contrast;
    s_config.black_ice_enabled       = env_is_black_ice_enabled();
    s_config.grade_advisor_enabled   = env_is_grade_advisor_enabled();
    s_config.driver_alerts_front_left_only = synth_is_driver_alerts_front_left_only();
    s_config.dead_reckoning_enabled     = dead_reckoning_is_enabled();
    s_config.battery_monitor_enabled    = battery_monitor_is_enabled();
    s_config.perspective_3d_map_enabled = nav_is_perspective_3d_map_enabled();
    s_config.speed_auto_zoom_enabled    = nav_is_speed_auto_zoom_enabled();
    s_config.auto_day_night_enabled     = day_night_is_enabled();
    s_config.auto_day_theme             = day_night_get_day_theme();
    s_config.auto_night_theme           = day_night_get_night_theme();
    s_config.config_sync_server_persist = config_sync_is_persist_enabled();
    s_config.config_sync_server_enabled = (s_config.config_sync_server_persist && config_sync_is_enabled());
    s_config.power_saver_enabled        = power_saver_is_enabled();
    s_config.music_receiver_enabled     = media_bridge_is_music_receiver_enabled();
    s_config.spotify_remote_enabled     = media_bridge_is_spotify_remote_enabled();
    s_config.media_source_mode          = (uint8_t)g_media_bridge.source_mode;
    s_config.led_master_enabled         = led_alerts_is_master_enabled();
    s_config.led_alerts_enabled         = g_led_alerts.alerts_enabled;
    s_config.led_nav_cues_enabled       = g_led_alerts.nav_cues_enabled;
    s_config.led_status_cues_enabled    = g_led_alerts.status_cues_enabled;
    s_config.led_shift_light_enabled    = led_alerts_is_shift_light_enabled();
    s_config.auto_reverse_hud_enabled   = reverse_hud_is_enabled();
    s_config.stealth_blackout_enabled   = day_night_is_stealth_enabled();
    s_config.stealth_auto_prompt_enabled= day_night_is_stealth_auto_prompt_enabled();
    s_config.trip_summary_enabled       = trip_summary_is_enabled();
    s_config.last_parked_pin_enabled    = trip_summary_is_parked_pin_enabled();
    s_config.startup_trip_prompt_enabled= trip_summary_is_startup_prompt_enabled();
    s_config.live_weather_enabled       = media_bridge_is_live_weather_enabled();
    s_config.tactile_clicks_enabled     = synth_is_tactile_clicks_enabled();
    s_config.touch_lock_enabled         = controls_is_touch_locked();
    s_config.bt_audio_enabled           = bt_bridge_is_audio_enabled();
    s_config.bt_calls_enabled           = bt_bridge_is_calls_enabled();
    s_config.bt_mic_mode                = (uint8_t)bt_bridge_get_mic_mode();
    s_config.theme                   = theme_get_current();

    // Pack 24 base + 8 extended boolean flags into single 32-bit word
    uint32_t flags = 0;
    if (s_config.camera_alerts_enabled)       flags |= (1 << 0);
    if (s_config.tire_monitor_enabled)        flags |= (1 << 1);
    if (s_config.hypermiling_guy_enabled)     flags |= (1 << 2);
    if (s_config.synth_master_enabled)        flags |= (1 << 3);
    if (s_config.synth_turbo_bov)             flags |= (1 << 4);
    if (s_config.synth_overrun_pops)          flags |= (1 << 5);
    if (s_config.synth_upshift_fart)          flags |= (1 << 6);
    if (s_config.synth_supercharger)          flags |= (1 << 7);
    if (s_config.synth_wastegate_flutter)     flags |= (1 << 8);
    if (s_config.synth_dogbox_gear_whine)     flags |= (1 << 9);
    if (s_config.synth_anti_lag_shotgun)      flags |= (1 << 10);
    if (s_config.synth_tire_scrub_squeal)     flags |= (1 << 11);
    if (s_config.synth_touge_speed_chime)     flags |= (1 << 12);
    if (s_config.speed_limit_enabled)         flags |= (1 << 13);
    if (s_config.shift_analyzer_enabled)      flags |= (1 << 14);
    if (s_config.carbon_check_enabled)        flags |= (1 << 15);
    if (s_config.octane_meter_enabled)        flags |= (1 << 16);
    if (s_config.cold_protection_enabled)     flags |= (1 << 17);
    if (s_config.brake_thermal_enabled)       flags |= (1 << 18);
    if (s_config.audio_ducking_enabled)       flags |= (1 << 19);
    if (s_config.corner_advisory_enabled)     flags |= (1 << 20);
    if (s_config.voice_prompts_enabled)       flags |= (1 << 21);
    if (s_config.turn_speed_enabled)          flags |= (1 << 22);
    if (s_config.accessibility_high_contrast) flags |= (1 << 23);
    if (s_config.black_ice_enabled)             flags |= (1UL << 24);
    if (s_config.grade_advisor_enabled)         flags |= (1UL << 25);
    if (s_config.stereo_3d_depth_enabled)       flags |= (1UL << 26);
    if (s_config.gravel_gui_enabled)            flags |= (1UL << 27);
    if (s_config.driver_alerts_front_left_only) flags |= (1UL << 28);
    if (s_config.dead_reckoning_enabled)        flags |= (1UL << 29);
    if (s_config.battery_monitor_enabled)       flags |= (1UL << 30);
    if (s_config.perspective_3d_map_enabled)    flags |= (1UL << 31);

    uint32_t ext_flags = 0;
    if (s_config.speed_auto_zoom_enabled)       ext_flags |= (1UL << 0);
    if (s_config.auto_day_night_enabled)        ext_flags |= (1UL << 1);
    if (s_config.config_sync_server_persist)    ext_flags |= (1UL << 2);
    if (s_config.config_sync_server_persist && s_config.config_sync_server_enabled) ext_flags |= (1UL << 3);
    if (s_config.hw_model == 1)                 ext_flags |= (1UL << 4);
    if (s_config.power_saver_enabled)           ext_flags |= (1UL << 5);
    if (s_config.bottom_half_rate_enabled)      ext_flags |= (1UL << 6);
    if (s_config.hw_model_selected)             ext_flags |= (1UL << 7);
    if (s_config.music_receiver_enabled)        ext_flags |= (1UL << 8);
    if (s_config.spotify_remote_enabled)        ext_flags |= (1UL << 9);
    ext_flags |= ((uint32_t)(s_config.media_source_mode & 0x3) << 10);
    if (s_config.led_master_enabled)            ext_flags |= (1UL << 12);
    if (s_config.led_alerts_enabled)            ext_flags |= (1UL << 13);
    if (s_config.led_nav_cues_enabled)          ext_flags |= (1UL << 14);
    if (s_config.led_status_cues_enabled)       ext_flags |= (1UL << 15);
    if (s_config.led_shift_light_enabled)       ext_flags |= (1UL << 16);
    if (s_config.auto_reverse_hud_enabled)      ext_flags |= (1UL << 17);
    if (s_config.stealth_blackout_enabled)      ext_flags |= (1UL << 18);
    if (s_config.stealth_auto_prompt_enabled)   ext_flags |= (1UL << 19);
    if (s_config.trip_summary_enabled)          ext_flags |= (1UL << 20);
    if (s_config.last_parked_pin_enabled)       ext_flags |= (1UL << 21);
    if (s_config.live_weather_enabled)          ext_flags |= (1UL << 22);
    if (s_config.tactile_clicks_enabled)        ext_flags |= (1UL << 23);
    if (s_config.touch_lock_enabled)            ext_flags |= (1UL << 24);
    if (s_config.startup_trip_prompt_enabled)   ext_flags |= (1UL << 25);
    if (s_config.bt_audio_enabled)              ext_flags |= (1UL << 26);
    if (s_config.bt_calls_enabled)              ext_flags |= (1UL << 27);
    ext_flags |= ((uint32_t)(s_config.bt_mic_mode & 0x3) << 28);

    // Pack 8 gauge slot PIDs (4 bits each = 32-bit word)
    uint32_t slot_mask = 0;
    for (int i = 0; i < MAX_GAUGE_SLOTS; i++) {
        slot_mask |= ((uint32_t)(s_config.slot_pids[i] & 0xF) << (i * 4));
    }

    snprintf(out_buf, buf_len,
             "VW32:%d:%d:%d:%d:%.2f:%.2f:%.2f:%.2f:%.2f:%.2f:%lX:%.2f:%d:%lu:%d:%.2f:%d:%d:%d:%08lX:%d:%d:%lX:%d:%d",
             s_config.style, s_config.theme, s_config.units, s_config.conn_mode,
             s_config.gauge_scale, s_config.tile_scale, s_config.text_scale,
             s_config.model_3d_scale, s_config.shift_bar_scale, s_config.map_scale,
             (unsigned long)flags, s_config.gas_price_per_gal,
             (int)s_config.mii_mode, (unsigned long)s_config.mii_behavior_mask,
             (int)s_config.synth_tone_mode, s_config.synth_volume,
             (int)s_config.speed_limit_source, s_config.manual_speed_limit,
             (int)s_config.nav_verbosity, (unsigned long)slot_mask,
             (int)s_config.split_left_pane, (int)s_config.split_right_pane,
             (unsigned long)ext_flags, (int)s_config.auto_day_theme, (int)s_config.auto_night_theme);
    return true;
}

bool layout_import_qr_string(const char* in_str) {
    if (!in_str) return false;

    // Check for v3.2 / V3.15 / V3.1 / V3.0 / V2.5 / V2.4 format with all features
    bool is_v32  = (strncmp(in_str, "VW32:", 5) == 0);
    bool is_v315 = (strncmp(in_str, "VW315:", 6) == 0);
    bool is_v31  = (strncmp(in_str, "VW31:", 5) == 0);
    bool is_v30  = (strncmp(in_str, "VW30:", 5) == 0);
    bool is_v25  = (strncmp(in_str, "VW25:", 5) == 0);
    bool is_v24  = (strncmp(in_str, "VW24:", 5) == 0);
    if (is_v32 || is_v315 || is_v31 || is_v30 || is_v25 || is_v24) {
        int style, theme, units, conn, mii_m, synth_t, sl_src, sl_val, verb;
        int sp_l = 0, sp_r = 1;
        int day_thm = THEME_VW_INDIGO, ngt_thm = THEME_STEALTH_OLED_RED;
        float g_scale, ti_scale, tx_scale, m3_scale, sh_scale, mp_scale, gas_p, synth_vol;
        unsigned long flags, mii_b, slot_m, ext_flags = 0;

        const char* payload = is_v315 ? (in_str + 6) : (in_str + 5);
        int parsed = sscanf(payload, "%d:%d:%d:%d:%f:%f:%f:%f:%f:%f:%lx:%f:%d:%lu:%d:%f:%d:%d:%d:%lx:%d:%d:%lx:%d:%d",
                            &style, &theme, &units, &conn,
                            &g_scale, &ti_scale, &tx_scale, &m3_scale, &sh_scale, &mp_scale,
                            &flags, &gas_p, &mii_m, &mii_b,
                            &synth_t, &synth_vol, &sl_src, &sl_val, &verb, &slot_m,
                            &sp_l, &sp_r, &ext_flags, &day_thm, &ngt_thm);
        if (parsed >= 20) {

            s_config.style = (layout_style_id_t)style;
            s_config.theme = (dashboard_theme_id_t)theme;
            s_config.units = (units_system_t)units;
            s_config.conn_mode = (connection_mode_t)conn;

            s_config.gauge_scale     = g_scale;
            s_config.tile_scale      = ti_scale;
            s_config.text_scale      = tx_scale;
            s_config.model_3d_scale  = m3_scale;
            s_config.shift_bar_scale = sh_scale;
            s_config.map_scale       = mp_scale;

            s_config.camera_alerts_enabled       = ((flags & (1 << 0)) != 0);
            s_config.tire_monitor_enabled        = ((flags & (1 << 1)) != 0);
            s_config.hypermiling_guy_enabled     = ((flags & (1 << 2)) != 0);
            s_config.synth_master_enabled        = ((flags & (1 << 3)) != 0);
            s_config.synth_turbo_bov             = ((flags & (1 << 4)) != 0);
            s_config.synth_overrun_pops          = ((flags & (1 << 5)) != 0);
            s_config.synth_upshift_fart          = ((flags & (1 << 6)) != 0);
            s_config.synth_supercharger          = ((flags & (1 << 7)) != 0);
            s_config.synth_wastegate_flutter     = ((flags & (1 << 8)) != 0);
            s_config.synth_dogbox_gear_whine     = ((flags & (1 << 9)) != 0);
            s_config.synth_anti_lag_shotgun      = ((flags & (1 << 10)) != 0);
            s_config.synth_tire_scrub_squeal     = ((flags & (1 << 11)) != 0);
            s_config.synth_touge_speed_chime     = ((flags & (1 << 12)) != 0);
            s_config.speed_limit_enabled         = ((flags & (1 << 13)) != 0);
            s_config.shift_analyzer_enabled      = ((flags & (1 << 14)) != 0);
            s_config.carbon_check_enabled        = ((flags & (1 << 15)) != 0);
            s_config.octane_meter_enabled        = ((flags & (1 << 16)) != 0);
            s_config.cold_protection_enabled     = ((flags & (1 << 17)) != 0);
            s_config.brake_thermal_enabled       = ((flags & (1 << 18)) != 0);
            s_config.audio_ducking_enabled       = ((flags & (1 << 19)) != 0);
            s_config.corner_advisory_enabled     = ((flags & (1 << 20)) != 0);
            s_config.voice_prompts_enabled       = ((flags & (1 << 21)) != 0);
            s_config.turn_speed_enabled          = ((flags & (1 << 22)) != 0);
            s_config.accessibility_high_contrast = ((flags & (1 << 23)) != 0);

            if (parsed >= 22) {
                s_config.black_ice_enabled             = ((flags & (1UL << 24)) != 0);
                s_config.grade_advisor_enabled         = ((flags & (1UL << 25)) != 0);
                s_config.stereo_3d_depth_enabled       = ((flags & (1UL << 26)) != 0);
                s_config.gravel_gui_enabled            = ((flags & (1UL << 27)) != 0);
                s_config.driver_alerts_front_left_only = ((flags & (1UL << 28)) != 0);
                if (sp_l >= 0 && sp_l < SPLIT_PANE_COUNT) s_config.split_left_pane = (split_pane_module_t)sp_l;
                if (sp_r >= 0 && sp_r < SPLIT_PANE_COUNT) s_config.split_right_pane = (split_pane_module_t)sp_r;
            }
            if (parsed >= 25) {
                s_config.dead_reckoning_enabled     = ((flags & (1UL << 29)) != 0);
                s_config.battery_monitor_enabled    = ((flags & (1UL << 30)) != 0);
                s_config.perspective_3d_map_enabled = ((flags & (1UL << 31)) != 0);
                s_config.speed_auto_zoom_enabled    = ((ext_flags & (1UL << 0)) != 0);
                s_config.auto_day_night_enabled     = ((ext_flags & (1UL << 1)) != 0);
                s_config.config_sync_server_persist = ((ext_flags & (1UL << 2)) != 0);
                s_config.config_sync_server_enabled = (s_config.config_sync_server_persist && ((ext_flags & (1UL << 3)) != 0));
                if (day_thm >= 0 && day_thm < THEME_COUNT) s_config.auto_day_theme = (dashboard_theme_id_t)day_thm;
                if (ngt_thm >= 0 && ngt_thm < THEME_COUNT) s_config.auto_night_theme = (dashboard_theme_id_t)ngt_thm;
                if (is_v32 || is_v315 || is_v31 || is_v30 || is_v25) {
                    s_config.hw_model = ((ext_flags & (1UL << 4)) != 0) ? 1 : 0;
                    s_config.bottom_half_rate_enabled = ((ext_flags & (1UL << 6)) != 0);
                    s_config.hw_model_selected = ((ext_flags & (1UL << 7)) != 0);
                    g_power.hw_model = (hw_model_t)s_config.hw_model;
                    g_power.hw_model_selected = s_config.hw_model_selected;
                    osSetSpeedupEnable(s_config.hw_model == 1);
                    s_config.power_saver_enabled = ((ext_flags & (1UL << 5)) != 0);
                    g_power.power_saver_active = s_config.power_saver_enabled;
                    power_saver_save_to_sd();
                }
                if (is_v32 || is_v315 || is_v31 || is_v30) {
                    s_config.music_receiver_enabled = ((ext_flags & (1UL << 8)) != 0);
                    s_config.spotify_remote_enabled = ((ext_flags & (1UL << 9)) != 0);
                    uint8_t msrc = (uint8_t)((ext_flags >> 10) & 0x3);
                    if (msrc < MEDIA_SOURCE_COUNT) s_config.media_source_mode = msrc;
                }
                if (is_v32 || is_v315 || is_v31) {
                    s_config.led_master_enabled          = ((ext_flags & (1UL << 12)) != 0);
                    s_config.led_alerts_enabled          = ((ext_flags & (1UL << 13)) != 0);
                    s_config.led_nav_cues_enabled        = ((ext_flags & (1UL << 14)) != 0);
                    s_config.led_status_cues_enabled     = ((ext_flags & (1UL << 15)) != 0);
                    s_config.led_shift_light_enabled     = ((ext_flags & (1UL << 16)) != 0);
                    s_config.auto_reverse_hud_enabled    = ((ext_flags & (1UL << 17)) != 0);
                    s_config.stealth_blackout_enabled    = ((ext_flags & (1UL << 18)) != 0);
                    s_config.stealth_auto_prompt_enabled = ((ext_flags & (1UL << 19)) != 0);
                    s_config.trip_summary_enabled        = ((ext_flags & (1UL << 20)) != 0);
                    s_config.last_parked_pin_enabled     = ((ext_flags & (1UL << 21)) != 0);
                    s_config.live_weather_enabled        = ((ext_flags & (1UL << 22)) != 0);
                    s_config.tactile_clicks_enabled      = ((ext_flags & (1UL << 23)) != 0);
                    s_config.touch_lock_enabled          = ((ext_flags & (1UL << 24)) != 0);
                    s_config.startup_trip_prompt_enabled = (is_v32 || is_v315) ? ((ext_flags & (1UL << 25)) != 0) : false;
                }
                if (is_v32) {
                    s_config.bt_audio_enabled = ((ext_flags & (1UL << 26)) != 0);
                    s_config.bt_calls_enabled = ((ext_flags & (1UL << 27)) != 0);
                    uint8_t micm = (uint8_t)((ext_flags >> 28) & 0x3);
                    if (micm < BT_MIC_COUNT) s_config.bt_mic_mode = micm;
                }
            }

            s_config.gas_price_per_gal = gas_p;
            s_config.mii_mode          = (mii_placement_mode_t)mii_m;
            s_config.mii_behavior_mask = (uint32_t)mii_b;

            s_config.synth_tone_mode    = (uint8_t)synth_t;
            s_config.synth_volume       = synth_vol;
            s_config.speed_limit_source = (uint8_t)sl_src;
            s_config.manual_speed_limit = sl_val;
            s_config.nav_verbosity      = (nav_verbosity_t)verb;

            for (int i = 0; i < MAX_GAUGE_SLOTS; i++) {
                s_config.slot_pids[i] = (obd_pid_id_t)((slot_m >> (i * 4)) & 0xF);
            }

            layout_apply_to_subsystems();
            layout_save_to_sd();
            return true;
        }
    }
    // Backward compatibility with legacy VW23: format
    else if (strncmp(in_str, "VW23:", 5) == 0) {
        int style, theme, units, conn, cam, tire, hyper, mii_m;
        float g_scale, t_scale;
        unsigned long mii_b;

        if (sscanf(in_str, "VW23:%d:%d:%d:%d:%f:%f:%d:%d:%d:%d:%lu",
                   &style, &theme, &units, &conn, &g_scale, &t_scale,
                   &cam, &tire, &hyper, &mii_m, &mii_b) >= 11) {
            s_config.style = (layout_style_id_t)style;
            s_config.theme = (dashboard_theme_id_t)theme;
            s_config.units = (units_system_t)units;
            s_config.conn_mode = (connection_mode_t)conn;
            s_config.gauge_scale = g_scale;
            s_config.text_scale = t_scale;
            s_config.camera_alerts_enabled = (cam != 0);
            s_config.tire_monitor_enabled = (tire != 0);
            s_config.hypermiling_guy_enabled = (hyper != 0);
            s_config.mii_mode = (mii_placement_mode_t)mii_m;
            s_config.mii_behavior_mask = (uint32_t)mii_b;

            layout_apply_to_subsystems();
            layout_save_to_sd();
            return true;
        }
    }

    return false;
}
