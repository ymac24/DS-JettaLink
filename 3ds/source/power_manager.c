#include "power_manager.h"
#include "layout_manager.h"
#include "sound_synth.h"
#include "audio_player.h"
#include "dead_reckoning.h"
#include "battery_monitor.h"
#include "config_sync_server.h"
#include <stdio.h>
#include <string.h>

#define POWER_CONFIG_PATH "sdmc:/3ds/jetta_telemetry_v3_2_bluetooth/power_saver.cfg"

power_manager_state_t g_power;

static u64      s_last_ptmu_poll_ms    = 0;
static u64      s_last_input_ms        = 0;
static u64      s_parked_idle_start_ms = 0;
static u64      s_last_tick_ms         = 0;
static u32      s_saved_btm_raw        = 80;

static const char* s_fps_limit_names[PWR_FPS_COUNT] = {
    "Unlimited",
    "50 FPS/UPS",
    "25 FPS/UPS",
    "10 FPS/UPS",
    "5 FPS/UPS"
};

static const char* s_policy_names[PWR_POLICY_COUNT] = {
    "Offload BG Diags (Tire/Shift/BlkIce)",
    "Disable 3D Depth, 3D Map & Mii",
    "Mute Engine Synth (Keep FL Alerts)",
    "Power Down 3DS IMU (Dead-Reck)",
    "Dim Bottom LCD Backlight on Idle",
    "Parked Engine-OFF 5 FPS Deep Sleep",
    "Throttle Bottom Touch to 30Hz Idle",
    "Auto-Prompt at <= 1/4 Battery"
};

static int map_ptmu_level_to_pct(u8 lvl) {
    switch (lvl) {
        case 5:  return 100;
        case 4:  return 75;
        case 3:  return 50;
        case 2:  return 25;
        case 1:  return 10;
        default: return 0;
    }
}

static void init_default_policy(void) {
    g_power.policy.disable_bg_diagnostics    = true;
    g_power.policy.disable_3d_and_visuals    = true;
    g_power.policy.disable_engine_synth      = true;
    g_power.policy.disable_imu_dead_reck     = true;
    g_power.policy.disable_config_sync       = true;
    g_power.policy.dim_bottom_lcd            = true;
    g_power.policy.parked_deep_sleep_enabled = true;
    g_power.policy.throttle_bottom_screen    = true;
    g_power.policy.auto_prompt_quarter_batt  = true;
    g_power.fps_limit                        = PWR_FPS_UNLIMITED;
}

static void restore_bottom_lcd_backlight(void) {
    if (g_power.lcd_svc_ready && g_power.bottom_lcd_dimmed) {
        GSPLCD_SetBrightnessRaw(GSPLCD_SCREEN_BOTTOM, s_saved_btm_raw);
        g_power.bottom_lcd_dimmed = false;
    }
}

static void dim_bottom_lcd_backlight(void) {
    if (g_power.lcd_svc_ready && !g_power.bottom_lcd_dimmed) {
        u32 cur_raw = 80;
        if (R_SUCCEEDED(GSPLCD_GetBrightness(GSPLCD_SCREEN_BOTTOM, &cur_raw)) && cur_raw > 16) {
            s_saved_btm_raw = cur_raw;
        }
        GSPLCD_SetBrightnessRaw(GSPLCD_SCREEN_BOTTOM, 16);
        g_power.bottom_lcd_dimmed = true;
    }
}

static void capture_snapshot_from_config(const layout_config_t* cfg) {
    if (!cfg) return;
    g_power.snapshot.valid                      = true;
    g_power.snapshot.stereo_3d_depth_enabled    = cfg->stereo_3d_depth_enabled;
    g_power.snapshot.perspective_3d_map_enabled = cfg->perspective_3d_map_enabled;
    g_power.snapshot.mii_mode                   = (uint8_t)cfg->mii_mode;
    g_power.snapshot.synth_master_enabled       = cfg->synth_master_enabled;
    g_power.snapshot.shift_analyzer_enabled     = cfg->shift_analyzer_enabled;
    g_power.snapshot.carbon_check_enabled       = cfg->carbon_check_enabled;
    g_power.snapshot.octane_meter_enabled       = cfg->octane_meter_enabled;
    g_power.snapshot.cold_protection_enabled    = cfg->cold_protection_enabled;
    g_power.snapshot.brake_thermal_enabled      = cfg->brake_thermal_enabled;
    g_power.snapshot.battery_monitor_enabled    = cfg->battery_monitor_enabled;
    g_power.snapshot.tire_monitor_enabled       = cfg->tire_monitor_enabled;
    g_power.snapshot.hypermiling_guy_enabled    = cfg->hypermiling_guy_enabled;
    g_power.snapshot.dead_reckoning_enabled     = cfg->dead_reckoning_enabled;
    g_power.snapshot.config_sync_server_enabled = cfg->config_sync_server_enabled;
    g_power.snapshot.speed_auto_zoom_enabled    = cfg->speed_auto_zoom_enabled;
    g_power.snapshot.auto_day_night_enabled     = cfg->auto_day_night_enabled;
    g_power.snapshot.black_ice_enabled          = cfg->black_ice_enabled;
    g_power.snapshot.grade_advisor_enabled      = cfg->grade_advisor_enabled;
    g_power.snapshot.bottom_half_rate_enabled   = cfg->bottom_half_rate_enabled;
    g_power.snapshot.music_receiver_enabled     = cfg->music_receiver_enabled;
    g_power.snapshot.spotify_remote_enabled     = cfg->spotify_remote_enabled;
    g_power.snapshot.led_master_enabled         = cfg->led_master_enabled;
    g_power.snapshot.live_weather_enabled       = cfg->live_weather_enabled;
    g_power.snapshot.bt_audio_enabled           = cfg->bt_audio_enabled;
    g_power.snapshot.bt_calls_enabled           = cfg->bt_calls_enabled;
}

static void restore_snapshot_to_config(layout_config_t* cfg) {
    if (!cfg || !g_power.snapshot.valid) return;
    cfg->stereo_3d_depth_enabled    = g_power.snapshot.stereo_3d_depth_enabled;
    cfg->perspective_3d_map_enabled = g_power.snapshot.perspective_3d_map_enabled;
    cfg->mii_mode                   = (mii_placement_mode_t)g_power.snapshot.mii_mode;
    cfg->synth_master_enabled       = g_power.snapshot.synth_master_enabled;
    cfg->shift_analyzer_enabled     = g_power.snapshot.shift_analyzer_enabled;
    cfg->carbon_check_enabled       = g_power.snapshot.carbon_check_enabled;
    cfg->octane_meter_enabled       = g_power.snapshot.octane_meter_enabled;
    cfg->cold_protection_enabled    = g_power.snapshot.cold_protection_enabled;
    cfg->brake_thermal_enabled      = g_power.snapshot.brake_thermal_enabled;
    cfg->battery_monitor_enabled    = g_power.snapshot.battery_monitor_enabled;
    cfg->tire_monitor_enabled       = g_power.snapshot.tire_monitor_enabled;
    cfg->hypermiling_guy_enabled    = g_power.snapshot.hypermiling_guy_enabled;
    cfg->dead_reckoning_enabled     = g_power.snapshot.dead_reckoning_enabled;
    cfg->config_sync_server_enabled = g_power.snapshot.config_sync_server_enabled;
    cfg->speed_auto_zoom_enabled    = g_power.snapshot.speed_auto_zoom_enabled;
    cfg->auto_day_night_enabled     = g_power.snapshot.auto_day_night_enabled;
    cfg->black_ice_enabled          = g_power.snapshot.black_ice_enabled;
    cfg->grade_advisor_enabled      = g_power.snapshot.grade_advisor_enabled;
    cfg->bottom_half_rate_enabled   = g_power.snapshot.bottom_half_rate_enabled;
    cfg->music_receiver_enabled     = g_power.snapshot.music_receiver_enabled;
    cfg->spotify_remote_enabled     = g_power.snapshot.spotify_remote_enabled;
    cfg->led_master_enabled         = g_power.snapshot.led_master_enabled;
    cfg->live_weather_enabled       = g_power.snapshot.live_weather_enabled;
    cfg->bt_audio_enabled           = g_power.snapshot.bt_audio_enabled;
    cfg->bt_calls_enabled           = g_power.snapshot.bt_calls_enabled;
}

static void apply_power_policy_to_config(layout_config_t* cfg) {
    if (!cfg) return;

    // Keep core Navigation, Speed Limit, Camera Radar & FL driver chimes active!
    if (g_power.policy.disable_bg_diagnostics) {
        cfg->shift_analyzer_enabled  = false;
        cfg->carbon_check_enabled    = false;
        cfg->octane_meter_enabled    = false;
        cfg->cold_protection_enabled = false;
        cfg->brake_thermal_enabled   = false;
        cfg->battery_monitor_enabled = false;
        cfg->tire_monitor_enabled    = false;
        cfg->hypermiling_guy_enabled = false;
        cfg->black_ice_enabled       = false;
        cfg->grade_advisor_enabled   = false;
    }

    if (g_power.policy.disable_3d_and_visuals) {
        cfg->stereo_3d_depth_enabled    = false;
        cfg->perspective_3d_map_enabled = false;
        cfg->mii_mode                   = MII_MODE_OFF;
    }

    if (g_power.policy.disable_engine_synth) {
        cfg->synth_master_enabled = false;
    }

    if (g_power.policy.disable_imu_dead_reck) {
        cfg->dead_reckoning_enabled = false;
    }

    if (g_power.policy.disable_config_sync) {
        cfg->config_sync_server_enabled = false;
        cfg->music_receiver_enabled     = false;
        cfg->spotify_remote_enabled     = false;
        cfg->live_weather_enabled       = false;
        cfg->bt_audio_enabled           = false;
        cfg->bt_calls_enabled           = false;
    }
    if (g_power.policy.disable_3d_and_visuals) {
        cfg->led_master_enabled         = false;
    }

    if (g_power.policy.throttle_bottom_screen) {
        cfg->bottom_half_rate_enabled = true;
    }
}

void power_manager_init(void) {
    memset(&g_power, 0, sizeof(g_power));
    init_default_policy();

    bool is_new = false;
    APT_CheckNew3DS(&is_new);
    g_power.detected_new3ds = is_new;
    g_power.hw_model = is_new ? HW_MODEL_NEW_3DS : HW_MODEL_OLD_3DS;
    g_power.hw_model_selected = false;

    Result rc = ptmuInit();
    g_power.ptmu_ready = R_SUCCEEDED(rc);
    g_power.battery_level = 5;
    g_power.battery_pct_est = 100;
    g_power.ac_charging = false;

    if (g_power.ptmu_ready) {
        u8 lvl = 5, chg = 0;
        if (R_SUCCEEDED(PTMU_GetBatteryLevel(&lvl))) {
            g_power.battery_level = lvl;
            g_power.battery_pct_est = map_ptmu_level_to_pct(lvl);
        }
        if (R_SUCCEEDED(PTMU_GetBatteryChargeState(&chg))) {
            g_power.ac_charging = (chg != 0);
        }
    }

    Result lrc = gspLcdInit();
    g_power.lcd_svc_ready = R_SUCCEEDED(lrc);
    if (g_power.lcd_svc_ready) {
        u32 cur_raw = 80;
        if (R_SUCCEEDED(GSPLCD_GetBrightness(GSPLCD_SCREEN_BOTTOM, &cur_raw)) && cur_raw > 0) {
            s_saved_btm_raw = cur_raw;
        }
    }

    u64 now_ms = osGetTime();
    s_last_ptmu_poll_ms    = 0;
    s_last_input_ms        = now_ms;
    s_parked_idle_start_ms = now_ms;
    s_last_tick_ms         = 0;

    power_saver_load_from_sd();

    snprintf(g_power.status_str, sizeof(g_power.status_str),
             g_power.power_saver_active ? "PWR SAVER ON (Nav Active)" : "NORMAL MODE");
}

void power_manager_cleanup(void) {
    restore_bottom_lcd_backlight();
    power_saver_save_to_sd();
    if (g_power.lcd_svc_ready) {
        gspLcdExit();
        g_power.lcd_svc_ready = false;
    }
    if (g_power.ptmu_ready) {
        ptmuExit();
        g_power.ptmu_ready = false;
    }
}

void power_sync_with_layout(void) {
    layout_config_t* cfg = layout_get_current();
    if (!cfg) return;

    if (g_power.hw_model_selected) {
        cfg->hw_model_selected = true;
        cfg->hw_model = (uint8_t)g_power.hw_model;
    } else if (cfg->hw_model_selected) {
        g_power.hw_model_selected = true;
        g_power.hw_model = (hw_model_t)cfg->hw_model;
    }

    osSetSpeedupEnable(g_power.hw_model == HW_MODEL_NEW_3DS);

    if (g_power.power_saver_active || cfg->power_saver_enabled) {
        if (!g_power.snapshot.valid) {
            capture_snapshot_from_config(cfg);
        }
        g_power.power_saver_active = true;
        cfg->power_saver_enabled = true;
        apply_power_policy_to_config(cfg);
        layout_apply_to_subsystems();
    }

    gfxSet3D(cfg->stereo_3d_depth_enabled);
    snprintf(g_power.status_str, sizeof(g_power.status_str),
             "%s | %s | BATT %d%%",
             (g_power.hw_model == HW_MODEL_OLD_3DS) ? "O3DS" : "N3DS",
             g_power.power_saver_active ? power_get_fps_limit_name() : "FULL",
             g_power.battery_pct_est);
}

bool power_needs_hw_selector(void) {
    layout_config_t* cfg = layout_get_current();
    return (!g_power.hw_model_selected && (!cfg || !cfg->hw_model_selected));
}

void power_select_hw_model(hw_model_t model) {
    layout_config_t* cfg = layout_get_current();
    if (!cfg) return;

    g_power.hw_model = model;
    g_power.hw_model_selected = true;
    cfg->hw_model = (uint8_t)model;
    cfg->hw_model_selected = true;

    osSetSpeedupEnable(model == HW_MODEL_NEW_3DS);

    if (model == HW_MODEL_OLD_3DS) {
        // Old 3DS 60 FPS Optimization Profile (preserves Nav, Callouts, Gauges & FL Alerts)
        cfg->stereo_3d_depth_enabled    = false;
        cfg->perspective_3d_map_enabled = false;
        cfg->mii_mode                   = MII_MODE_OFF;
        cfg->synth_master_enabled       = false;
        cfg->bottom_half_rate_enabled   = true;
    } else {
        // New 3DS Full Features Profile
        cfg->stereo_3d_depth_enabled    = true;
        cfg->bottom_half_rate_enabled   = false;
    }

    gfxSet3D(cfg->stereo_3d_depth_enabled);
    layout_apply_to_subsystems();
    layout_save_to_sd();
    power_saver_save_to_sd();
}

void power_saver_set_enabled(bool enabled) {
    layout_config_t* cfg = layout_get_current();
    if (!cfg) return;

    if (enabled == g_power.power_saver_active && cfg->power_saver_enabled == enabled) {
        return;
    }

    if (enabled) {
        if (!g_power.snapshot.valid) {
            capture_snapshot_from_config(cfg);
        }
        apply_power_policy_to_config(cfg);
        g_power.power_saver_active = true;
        cfg->power_saver_enabled = true;
        g_power.low_battery_prompt_active = false;
        s_last_input_ms = osGetTime();
    } else {
        restore_bottom_lcd_backlight();
        if (g_power.snapshot.valid) {
            restore_snapshot_to_config(cfg);
            g_power.snapshot.valid = false;
        }
        g_power.power_saver_active = false;
        cfg->power_saver_enabled = false;
    }

    gfxSet3D(cfg->stereo_3d_depth_enabled);
    layout_apply_to_subsystems();
    layout_save_to_sd();
    power_saver_save_to_sd();

    snprintf(g_power.status_str, sizeof(g_power.status_str),
             "%s | %s | BATT %d%%",
             (g_power.hw_model == HW_MODEL_OLD_3DS) ? "O3DS" : "N3DS",
             g_power.power_saver_active ? power_get_fps_limit_name() : "FULL",
             g_power.battery_pct_est);
}

void power_saver_toggle(void) {
    power_saver_set_enabled(!g_power.power_saver_active);
}

bool power_saver_is_enabled(void) {
    return g_power.power_saver_active;
}

static bool* get_policy_ptr(int policy_idx) {
    switch (policy_idx) {
        case PWR_POLICY_DISABLE_BG_DIAG:     return &g_power.policy.disable_bg_diagnostics;
        case PWR_POLICY_DISABLE_3D_VISUALS:  return &g_power.policy.disable_3d_and_visuals;
        case PWR_POLICY_DISABLE_ENGINE_SYNTH:return &g_power.policy.disable_engine_synth;
        case PWR_POLICY_DISABLE_IMU_DR:      return &g_power.policy.disable_imu_dead_reck;
        case PWR_POLICY_DIM_BOTTOM_LCD:      return &g_power.policy.dim_bottom_lcd;
        case PWR_POLICY_PARKED_DEEP_SLEEP:   return &g_power.policy.parked_deep_sleep_enabled;
        case PWR_POLICY_THROTTLE_BOTTOM_UI:  return &g_power.policy.throttle_bottom_screen;
        case PWR_POLICY_AUTO_PROMPT_QUARTER: return &g_power.policy.auto_prompt_quarter_batt;
        default: return NULL;
    }
}

void power_toggle_policy(int policy_idx) {
    bool* ptr = get_policy_ptr(policy_idx);
    if (!ptr) return;
    *ptr = !(*ptr);

    if (policy_idx == PWR_POLICY_DIM_BOTTOM_LCD && !g_power.policy.dim_bottom_lcd) {
        restore_bottom_lcd_backlight();
    }
    if (policy_idx == PWR_POLICY_PARKED_DEEP_SLEEP && !g_power.policy.parked_deep_sleep_enabled) {
        g_power.parked_deep_sleep_active = false;
    }

    // If Power Saver is already ON, cleanly re-evaluate against the stored user snapshot
    if (g_power.power_saver_active) {
        layout_config_t* cfg = layout_get_current();
        if (cfg && g_power.snapshot.valid) {
            restore_snapshot_to_config(cfg);
            apply_power_policy_to_config(cfg);
            gfxSet3D(cfg->stereo_3d_depth_enabled);
            layout_apply_to_subsystems();
            layout_save_to_sd();
        }
    }
    power_saver_save_to_sd();
}

bool power_get_policy_flag(int policy_idx) {
    bool* ptr = get_policy_ptr(policy_idx);
    return ptr ? *ptr : false;
}

const char* power_get_policy_name(int policy_idx) {
    if (policy_idx >= 0 && policy_idx < PWR_POLICY_COUNT) {
        return s_policy_names[policy_idx];
    }
    return "Unknown Policy";
}

void power_cycle_fps_limit(void) {
    g_power.fps_limit = (power_fps_limit_t)(((int)g_power.fps_limit + 1) % PWR_FPS_COUNT);
    power_saver_save_to_sd();
}

power_fps_limit_t power_get_fps_limit(void) {
    return g_power.fps_limit;
}

const char* power_get_fps_limit_name(void) {
    if (g_power.fps_limit >= 0 && g_power.fps_limit < PWR_FPS_COUNT) {
        return s_fps_limit_names[g_power.fps_limit];
    }
    return "Unlimited";
}

bool power_should_run_tick(u64 now_ms, u32 kDown) {
    if (kDown != 0) {
        s_last_tick_ms = now_ms;
        return true;
    }

    u64 interval_ms = 0;
    if (g_power.parked_deep_sleep_active) {
        interval_ms = 200; // 4.4 Parked Deep Sleep cadence: 5 FPS / UPS
    } else if (g_power.power_saver_active) {
        switch (g_power.fps_limit) {
            case PWR_FPS_5:         interval_ms = 200; break;
            case PWR_FPS_10:        interval_ms = 100; break;
            case PWR_FPS_25:        interval_ms = 40;  break;
            case PWR_FPS_50:        interval_ms = 20;  break;
            case PWR_FPS_UNLIMITED:
            default:                interval_ms = 0;   break;
        }
    }

    if (interval_ms == 0) {
        s_last_tick_ms = now_ms;
        return true;
    }

    if ((now_ms - s_last_tick_ms) < interval_ms) {
        return false;
    }

    s_last_tick_ms = now_ms;
    return true;
}

void power_prompt_accept(void) {
    g_power.low_battery_prompt_active = false;
    g_power.low_battery_prompt_dismissed = false;
    power_saver_set_enabled(true);
}

void power_prompt_dismiss(void) {
    g_power.low_battery_prompt_active = false;
    g_power.low_battery_prompt_dismissed = true;
}

void power_manager_update_vehicle(float rpm, float speed_mph, u32 kDown, u32 kHeld) {
    u64 now_ms = osGetTime();
    bool user_input = (kDown != 0 || (kHeld & KEY_TOUCH) != 0);

    if (user_input) {
        s_last_input_ms = now_ms;
        restore_bottom_lcd_backlight();
    }

    // 4.4 Parked / Engine-OFF Deep Sleep Detection (5 FPS after 45s idle & RPM=0 & Speed=0)
    if (rpm >= 50.0f || speed_mph >= 1.0f || user_input || !g_power.policy.parked_deep_sleep_enabled) {
        s_parked_idle_start_ms = now_ms;
        if (g_power.parked_deep_sleep_active) {
            g_power.parked_deep_sleep_active = false;
            restore_bottom_lcd_backlight();
        }
    } else if ((now_ms - s_parked_idle_start_ms) >= 45000) {
        g_power.parked_deep_sleep_active = true;
    }

    // 4.3 Bottom LCD Backlight Auto-Dim in Power Saver (or Parked Deep Sleep) after 8s idle
    if (!g_power.low_battery_prompt_active &&
        ((g_power.power_saver_active && g_power.policy.dim_bottom_lcd && (now_ms - s_last_input_ms) >= 8000) ||
         (g_power.parked_deep_sleep_active && g_power.policy.dim_bottom_lcd))) {
        dim_bottom_lcd_backlight();
    }
}

void power_manager_update(void) {
    g_power.frame_counter++;

    u64 now_ms = osGetTime();
    if (now_ms - s_last_ptmu_poll_ms < 2000) return;
    s_last_ptmu_poll_ms = now_ms;

    if (g_power.ptmu_ready) {
        u8 lvl = g_power.battery_level;
        u8 chg = 0;
        if (R_SUCCEEDED(PTMU_GetBatteryLevel(&lvl))) {
            g_power.battery_level = lvl;
            g_power.battery_pct_est = map_ptmu_level_to_pct(lvl);
        }
        if (R_SUCCEEDED(PTMU_GetBatteryChargeState(&chg))) {
            g_power.ac_charging = (chg != 0);
        }

        // Reset dismissal once battery recovers above 1/4 or charger is connected
        if (g_power.ac_charging || g_power.battery_level >= 3) {
            g_power.low_battery_prompt_dismissed = false;
            g_power.low_battery_prompt_active = false;
        }
        // Automatically prompt to turn Power Saver ON at <= 1/4 battery left (level <= 2)
        else if (g_power.policy.auto_prompt_quarter_batt &&
                 !g_power.power_saver_active &&
                 !g_power.low_battery_prompt_dismissed &&
                 !g_power.low_battery_prompt_active &&
                 g_power.battery_level > 0 && g_power.battery_level <= 2) {
            restore_bottom_lcd_backlight();
            g_power.low_battery_prompt_active = true;
            synth_trigger_driver_alert(DRIVER_ALERT_NAV_APPROACH);
        }
    }

    snprintf(g_power.status_str, sizeof(g_power.status_str),
             "%s | %s | BATT %d%%",
             (g_power.hw_model == HW_MODEL_OLD_3DS) ? "O3DS" : "N3DS",
             g_power.parked_deep_sleep_active ? "PARK 5FPS" :
             (g_power.power_saver_active ? power_get_fps_limit_name() : "FULL"),
             g_power.battery_pct_est);
}

bool power_should_render_bottom(u32 kDown, u32 kHeld) {
    if (kDown != 0 || (kHeld & KEY_TOUCH)) return true; // Instant 60Hz wake on input

    layout_config_t* cfg = layout_get_current();
    bool throttle = (cfg && cfg->bottom_half_rate_enabled) ||
                    (g_power.power_saver_active && g_power.policy.throttle_bottom_screen);
    if (!throttle) return true;
    return (g_power.frame_counter & 1U) == 0U;
}

bool power_saver_load_from_sd(void) {
    FILE* f = fopen(POWER_CONFIG_PATH, "r");
    if (!f) return false;

    char line[128];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        int ival = 0;

        if      (sscanf(line, "hw_selected=%d", &ival) == 1)  g_power.hw_model_selected = (ival != 0);
        else if (sscanf(line, "hw_model=%d", &ival) == 1)     g_power.hw_model = (ival == 0) ? HW_MODEL_OLD_3DS : HW_MODEL_NEW_3DS;
        else if (sscanf(line, "pwr_active=%d", &ival) == 1)   g_power.power_saver_active = (ival != 0);
        else if (sscanf(line, "pol_fps_limit=%d", &ival) == 1 && ival >= 0 && ival < PWR_FPS_COUNT) g_power.fps_limit = (power_fps_limit_t)ival;
        else if (sscanf(line, "pol_bg=%d", &ival) == 1)       g_power.policy.disable_bg_diagnostics = (ival != 0);
        else if (sscanf(line, "pol_3d=%d", &ival) == 1)       g_power.policy.disable_3d_and_visuals = (ival != 0);
        else if (sscanf(line, "pol_synth=%d", &ival) == 1)    g_power.policy.disable_engine_synth = (ival != 0);
        else if (sscanf(line, "pol_imu=%d", &ival) == 1)      g_power.policy.disable_imu_dead_reck = (ival != 0);
        else if (sscanf(line, "pol_sync=%d", &ival) == 1)     g_power.policy.disable_config_sync = (ival != 0);
        else if (sscanf(line, "pol_dim_lcd=%d", &ival) == 1)  g_power.policy.dim_bottom_lcd = (ival != 0);
        else if (sscanf(line, "pol_parked=%d", &ival) == 1)   g_power.policy.parked_deep_sleep_enabled = (ival != 0);
        else if (sscanf(line, "pol_btm=%d", &ival) == 1)      g_power.policy.throttle_bottom_screen = (ival != 0);
        else if (sscanf(line, "pol_prompt=%d", &ival) == 1)   g_power.policy.auto_prompt_quarter_batt = (ival != 0);
        else if (sscanf(line, "snap_valid=%d", &ival) == 1)   g_power.snapshot.valid = (ival != 0);
        else if (sscanf(line, "snap_3d=%d", &ival) == 1)      g_power.snapshot.stereo_3d_depth_enabled = (ival != 0);
        else if (sscanf(line, "snap_map3d=%d", &ival) == 1)   g_power.snapshot.perspective_3d_map_enabled = (ival != 0);
        else if (sscanf(line, "snap_mii=%d", &ival) == 1)     g_power.snapshot.mii_mode = (uint8_t)ival;
        else if (sscanf(line, "snap_synth=%d", &ival) == 1)   g_power.snapshot.synth_master_enabled = (ival != 0);
        else if (sscanf(line, "snap_shift=%d", &ival) == 1)   g_power.snapshot.shift_analyzer_enabled = (ival != 0);
        else if (sscanf(line, "snap_carb=%d", &ival) == 1)    g_power.snapshot.carbon_check_enabled = (ival != 0);
        else if (sscanf(line, "snap_oct=%d", &ival) == 1)     g_power.snapshot.octane_meter_enabled = (ival != 0);
        else if (sscanf(line, "snap_cold=%d", &ival) == 1)    g_power.snapshot.cold_protection_enabled = (ival != 0);
        else if (sscanf(line, "snap_brk=%d", &ival) == 1)     g_power.snapshot.brake_thermal_enabled = (ival != 0);
        else if (sscanf(line, "snap_bat=%d", &ival) == 1)     g_power.snapshot.battery_monitor_enabled = (ival != 0);
        else if (sscanf(line, "snap_tire=%d", &ival) == 1)    g_power.snapshot.tire_monitor_enabled = (ival != 0);
        else if (sscanf(line, "snap_hyp=%d", &ival) == 1)     g_power.snapshot.hypermiling_guy_enabled = (ival != 0);
        else if (sscanf(line, "snap_dr=%d", &ival) == 1)      g_power.snapshot.dead_reckoning_enabled = (ival != 0);
        else if (sscanf(line, "snap_sync=%d", &ival) == 1)    g_power.snapshot.config_sync_server_enabled = (ival != 0);
        else if (sscanf(line, "snap_zoom=%d", &ival) == 1)    g_power.snapshot.speed_auto_zoom_enabled = (ival != 0);
        else if (sscanf(line, "snap_adn=%d", &ival) == 1)     g_power.snapshot.auto_day_night_enabled = (ival != 0);
        else if (sscanf(line, "snap_ice=%d", &ival) == 1)     g_power.snapshot.black_ice_enabled = (ival != 0);
        else if (sscanf(line, "snap_grd=%d", &ival) == 1)     g_power.snapshot.grade_advisor_enabled = (ival != 0);
        else if (sscanf(line, "snap_btm=%d", &ival) == 1)     g_power.snapshot.bottom_half_rate_enabled = (ival != 0);
        else if (sscanf(line, "snap_mrx=%d", &ival) == 1)     g_power.snapshot.music_receiver_enabled = (ival != 0);
        else if (sscanf(line, "snap_spr=%d", &ival) == 1)     g_power.snapshot.spotify_remote_enabled = (ival != 0);
        else if (sscanf(line, "snap_led=%d", &ival) == 1)     g_power.snapshot.led_master_enabled = (ival != 0);
        else if (sscanf(line, "snap_wx=%d", &ival) == 1)      g_power.snapshot.live_weather_enabled = (ival != 0);
        else if (sscanf(line, "snap_bta=%d", &ival) == 1)     g_power.snapshot.bt_audio_enabled = (ival != 0);
        else if (sscanf(line, "snap_btc=%d", &ival) == 1)     g_power.snapshot.bt_calls_enabled = (ival != 0);
    }

    fclose(f);
    return true;
}

bool power_saver_save_to_sd(void) {
    FILE* f = fopen(POWER_CONFIG_PATH, "w");
    if (!f) return false;

    fprintf(f, "# Jetta 3DS v3.2_Bluetooth Power Saver & Hardware Profile\n");
    fprintf(f, "hw_selected=%d\n", g_power.hw_model_selected ? 1 : 0);
    fprintf(f, "hw_model=%d\n", (int)g_power.hw_model);
    fprintf(f, "pwr_active=%d\n", g_power.power_saver_active ? 1 : 0);
    fprintf(f, "pol_fps_limit=%d\n", (int)g_power.fps_limit);
    fprintf(f, "pol_bg=%d\n", g_power.policy.disable_bg_diagnostics ? 1 : 0);
    fprintf(f, "pol_3d=%d\n", g_power.policy.disable_3d_and_visuals ? 1 : 0);
    fprintf(f, "pol_synth=%d\n", g_power.policy.disable_engine_synth ? 1 : 0);
    fprintf(f, "pol_imu=%d\n", g_power.policy.disable_imu_dead_reck ? 1 : 0);
    fprintf(f, "pol_sync=%d\n", g_power.policy.disable_config_sync ? 1 : 0);
    fprintf(f, "pol_dim_lcd=%d\n", g_power.policy.dim_bottom_lcd ? 1 : 0);
    fprintf(f, "pol_parked=%d\n", g_power.policy.parked_deep_sleep_enabled ? 1 : 0);
    fprintf(f, "pol_btm=%d\n", g_power.policy.throttle_bottom_screen ? 1 : 0);
    fprintf(f, "pol_prompt=%d\n", g_power.policy.auto_prompt_quarter_batt ? 1 : 0);
    fprintf(f, "snap_valid=%d\n", g_power.snapshot.valid ? 1 : 0);
    fprintf(f, "snap_3d=%d\n", g_power.snapshot.stereo_3d_depth_enabled ? 1 : 0);
    fprintf(f, "snap_map3d=%d\n", g_power.snapshot.perspective_3d_map_enabled ? 1 : 0);
    fprintf(f, "snap_mii=%d\n", (int)g_power.snapshot.mii_mode);
    fprintf(f, "snap_synth=%d\n", g_power.snapshot.synth_master_enabled ? 1 : 0);
    fprintf(f, "snap_shift=%d\n", g_power.snapshot.shift_analyzer_enabled ? 1 : 0);
    fprintf(f, "snap_carb=%d\n", g_power.snapshot.carbon_check_enabled ? 1 : 0);
    fprintf(f, "snap_oct=%d\n", g_power.snapshot.octane_meter_enabled ? 1 : 0);
    fprintf(f, "snap_cold=%d\n", g_power.snapshot.cold_protection_enabled ? 1 : 0);
    fprintf(f, "snap_brk=%d\n", g_power.snapshot.brake_thermal_enabled ? 1 : 0);
    fprintf(f, "snap_bat=%d\n", g_power.snapshot.battery_monitor_enabled ? 1 : 0);
    fprintf(f, "snap_tire=%d\n", g_power.snapshot.tire_monitor_enabled ? 1 : 0);
    fprintf(f, "snap_hyp=%d\n", g_power.snapshot.hypermiling_guy_enabled ? 1 : 0);
    fprintf(f, "snap_dr=%d\n", g_power.snapshot.dead_reckoning_enabled ? 1 : 0);
    fprintf(f, "snap_sync=%d\n", g_power.snapshot.config_sync_server_enabled ? 1 : 0);
    fprintf(f, "snap_zoom=%d\n", g_power.snapshot.speed_auto_zoom_enabled ? 1 : 0);
    fprintf(f, "snap_adn=%d\n", g_power.snapshot.auto_day_night_enabled ? 1 : 0);
    fprintf(f, "snap_ice=%d\n", g_power.snapshot.black_ice_enabled ? 1 : 0);
    fprintf(f, "snap_grd=%d\n", g_power.snapshot.grade_advisor_enabled ? 1 : 0);
    fprintf(f, "snap_btm=%d\n", g_power.snapshot.bottom_half_rate_enabled ? 1 : 0);
    fprintf(f, "snap_mrx=%d\n", g_power.snapshot.music_receiver_enabled ? 1 : 0);
    fprintf(f, "snap_spr=%d\n", g_power.snapshot.spotify_remote_enabled ? 1 : 0);
    fprintf(f, "snap_led=%d\n", g_power.snapshot.led_master_enabled ? 1 : 0);
    fprintf(f, "snap_wx=%d\n", g_power.snapshot.live_weather_enabled ? 1 : 0);
    fprintf(f, "snap_bta=%d\n", g_power.snapshot.bt_audio_enabled ? 1 : 0);
    fprintf(f, "snap_btc=%d\n", g_power.snapshot.bt_calls_enabled ? 1 : 0);

    fclose(f);
    return true;
}
