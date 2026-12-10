#ifndef POWER_MANAGER_H
#define POWER_MANAGER_H

#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HW_MODEL_OLD_3DS = 0,
    HW_MODEL_NEW_3DS = 1
} hw_model_t;

typedef enum {
    PWR_FPS_UNLIMITED = 0,
    PWR_FPS_50,
    PWR_FPS_25,
    PWR_FPS_10,
    PWR_FPS_5,
    PWR_FPS_COUNT
} power_fps_limit_t;

typedef enum {
    PWR_POLICY_DISABLE_BG_DIAG = 0,     // Disable Tire, Shift, Carbon, Octane, Cold, Brake, Batt, Co-Pilot bg tasks
    PWR_POLICY_DISABLE_3D_VISUALS,      // Disable Stereoscopic 3D, 3D Map Cam, 3D Mii
    PWR_POLICY_DISABLE_ENGINE_SYNTH,    // Mute Channel 1 Engine Synth (keeps FL driver safety chimes ON)
    PWR_POLICY_DISABLE_IMU_DR,          // Shut down 3DS Accel/Gyro IMU hardware
    PWR_POLICY_DIM_BOTTOM_LCD,          // Auto-dim bottom LCD backlight after idle in Power Saver
    PWR_POLICY_PARKED_DEEP_SLEEP,       // Drop render/worker cadence to 5 FPS when parked >45s
    PWR_POLICY_THROTTLE_BOTTOM_UI,      // Render bottom screen at 30Hz idle (instant 60Hz on touch/keys)
    PWR_POLICY_AUTO_PROMPT_QUARTER,     // Auto-prompt when battery <= 1/4 (~25%, level <= 2)
    PWR_POLICY_COUNT
} power_policy_idx_t;

typedef struct {
    bool disable_bg_diagnostics;
    bool disable_3d_and_visuals;
    bool disable_engine_synth;
    bool disable_imu_dead_reck;
    bool disable_config_sync;
    bool throttle_bottom_screen;
    bool dim_bottom_lcd;
    bool parked_deep_sleep_enabled;
    bool auto_prompt_quarter_batt;
} power_policy_t;

// Full user setting snapshot for single-button toggle + persistent revert across reboots
typedef struct {
    bool    valid;
    bool    stereo_3d_depth_enabled;
    bool    perspective_3d_map_enabled;
    uint8_t mii_mode;
    bool    synth_master_enabled;
    bool    shift_analyzer_enabled;
    bool    carbon_check_enabled;
    bool    octane_meter_enabled;
    bool    cold_protection_enabled;
    bool    brake_thermal_enabled;
    bool    battery_monitor_enabled;
    bool    tire_monitor_enabled;
    bool    hypermiling_guy_enabled;
    bool    dead_reckoning_enabled;
    bool    config_sync_server_enabled;
    bool    speed_auto_zoom_enabled;
    bool    auto_day_night_enabled;
    bool    black_ice_enabled;
    bool    grade_advisor_enabled;
    bool    bottom_half_rate_enabled;
    bool    music_receiver_enabled;
    bool    spotify_remote_enabled;
    bool    led_master_enabled;
    bool    live_weather_enabled;
    bool    bt_audio_enabled;
    bool    bt_calls_enabled;
} power_snapshot_t;

typedef struct {
    bool              hw_model_selected;
    hw_model_t        hw_model;
    bool              detected_new3ds;

    bool              power_saver_active;
    power_fps_limit_t fps_limit;
    power_policy_t    policy;
    power_snapshot_t  snapshot;

    bool              ptmu_ready;
    bool              lcd_svc_ready;
    bool              bottom_lcd_dimmed;
    u8                battery_level;       // 0..5 from PTMU_GetBatteryLevel (<= 2 is ~1/4 battery)
    int               battery_pct_est;     // 0, 10, 25, 50, 75, 100
    bool              ac_charging;

    bool              parked_deep_sleep_active; // 5 FPS cadence after >45s RPM=0 & Speed=0
    bool              low_battery_prompt_active;
    bool              low_battery_prompt_dismissed;

    uint32_t          frame_counter;
    char              status_str[64];
} power_manager_state_t;

extern power_manager_state_t g_power;

void power_manager_init(void);
void power_manager_cleanup(void);
void power_sync_with_layout(void);
void power_manager_update(void);
void power_manager_update_vehicle(float rpm, float speed_mph, u32 kDown, u32 kHeld);

// Hardware profile selector (First-Boot + Switchable in TAB_POWER)
bool power_needs_hw_selector(void);
void power_select_hw_model(hw_model_t model);

// Power Saver single-button snapshot/revert & policy menu
void power_saver_toggle(void);
void power_saver_set_enabled(bool enabled);
bool power_saver_is_enabled(void);
void power_toggle_policy(int policy_idx);
bool power_get_policy_flag(int policy_idx);
const char* power_get_policy_name(int policy_idx);

// Frame Rate Limiter (5, 10, 25, 50, Unlimited FPS/UPS)
void power_cycle_fps_limit(void);
power_fps_limit_t power_get_fps_limit(void);
const char* power_get_fps_limit_name(void);
bool power_should_run_tick(u64 now_ms, u32 kDown);

// Low battery 1/4 auto-prompt actions
void power_prompt_accept(void);
void power_prompt_dismiss(void);

// Frame-pacing optimization helpers
bool power_should_render_bottom(u32 kDown, u32 kHeld);

// Persistence
bool power_saver_load_from_sd(void);
bool power_saver_save_to_sd(void);

#ifdef __cplusplus
}
#endif

#endif // POWER_MANAGER_H
