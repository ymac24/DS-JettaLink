#ifndef POWERTRAIN_HEALTH_H
#define POWERTRAIN_HEALTH_H

#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// 09G Shift Flare & Solenoid Wear
typedef struct {
    uint32_t last_shift_start_ms;
    int      from_gear;
    int      to_gear;
    uint32_t shift_duration_ms;
    float    rpm_flare_amount;
    bool     shift_in_progress;
    bool     flare_detected;
    char     shift_solenoid_warning[64];
    uint32_t flare_count;
    uint32_t max_flare_duration_ms;
} shift_flare_state_t;

// 07K Carbon Buildup & Idle Vacuum Check
typedef struct {
    float idle_map_kpa_avg;
    uint32_t idle_samples;
    bool  carbon_warning;
    bool  vacuum_leak_warning;
    char  status_message[64];
} carbon_check_state_t;

// 5-Cylinder Octane & Knock Adaptation
typedef struct {
    float avg_timing_pull_deg;
    float max_cyl_knock_deg;
    int   worst_cylinder; // 1 to 5
    int   estimated_octane_rating; // 87 to 93
    bool  isolated_cylinder_issue;
    char  octane_status_str[64];
} octane_meter_state_t;

// Cold Protection Limiter / Advisory
typedef struct {
    bool  is_cold;
    bool  rev_limit_exceeded;
    bool  throttle_limit_exceeded;
    float max_advised_rpm;
    float max_advised_throttle_pct;
    char  cold_warning_str[64];
} cold_protection_state_t;

// Powertrain Health Master State
typedef struct {
    // User Preference Toggles (Memory stored in layout.cfg)
    bool shift_analyzer_enabled;
    bool carbon_check_enabled;
    bool octane_meter_enabled;
    bool cold_protection_enabled;

    shift_flare_state_t     shift_flare;
    carbon_check_state_t    carbon_check;
    octane_meter_state_t    octane_meter;
    cold_protection_state_t cold_protection;

    // Direct Access Aliases for UI & Telemetry HUD
    float idle_vacuum_inhg;
    bool  carbon_buildup_flag;
    int   estimated_octane_rating;
    float global_knock_retard_deg;
    bool  cold_protection_active;
    bool  cold_warning_trigger;
    struct {
        bool     warning_active;
        int      gear_from;
        int      gear_to;
        uint32_t duration_ms;
        int      solenoid_warning; // 90 for N90, 92 for N92
    } last_flare;
} powertrain_health_state_t;

void powertrain_health_init(void);
void powertrain_health_cleanup(void);
void powertrain_health_update(float rpm, float throttle_pct, float map_kpa, float baro_kpa,
                              int current_gear, int target_gear, float ect_c, float atf_c,
                              float speed_mph, float cyl_knock[5], float ac_pressure_bar,
                              float dt_sec);

// Toggles & Control API
void powertrain_health_toggle_shift_analyzer(void);
void powertrain_health_toggle_carbon_check(void);
void powertrain_health_toggle_octane_meter(void);
void powertrain_health_toggle_cold_protection(void);

void powertrain_health_set_shift_analyzer_enabled(bool enabled);
void powertrain_health_set_carbon_check_enabled(bool enabled);
void powertrain_health_set_octane_meter_enabled(bool enabled);
void powertrain_health_set_cold_protection_enabled(bool enabled);

const powertrain_health_state_t* powertrain_health_get_state(void);

extern powertrain_health_state_t g_powertrain_health;
#define g_powertrain g_powertrain_health

#ifdef __cplusplus
}
#endif

#endif // POWERTRAIN_HEALTH_H
