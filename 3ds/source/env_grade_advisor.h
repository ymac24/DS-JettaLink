#ifndef ENV_GRADE_ADVISOR_H
#define ENV_GRADE_ADVISOR_H

#include <3ds.h>
#include <citro2d.h>
#include <stdbool.h>
#include <stdint.h>
#include "telemetry.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ELEV_PROFILE_SAMPLES 32

typedef enum {
    ICE_RISK_NONE = 0,
    ICE_RISK_WATCH = 1,        // <= 37F (3C) surface freeze watch
    ICE_RISK_WARNING = 2,      // <= 34F or falling barometer moisture freeze risk
    ICE_RISK_BRIDGE_SEVERE = 3 // High elevation pass or bridge deck freeze risk
} black_ice_risk_t;

typedef struct {
    // C.1 Barometric & Ambient Road Black Ice Warning
    bool black_ice_enabled;
    float ambient_temp_c;
    float ambient_temp_f;
    float baro_kpa;
    float baro_baseline_kpa;
    float baro_delta_kpa;
    float altitude_m;
    float altitude_ft;
    float elev_delta_m;
    black_ice_risk_t ice_risk;
    bool bridge_or_pass_alert;
    bool ice_warning_active;
    bool ice_alert_dismissed;
    char ice_status_str[64];

    // C.2 Elevation Profile & Mountain Grade + Suggested 09G Gear Advisor
    bool grade_advisor_enabled;
    float profile_alt_m[ELEV_PROFILE_SAMPLES];
    float profile_grade_pct[ELEV_PROFILE_SAMPLES];
    int profile_head;
    float current_grade_pct;
    float upcoming_grade_pct;
    vag_gear_t suggested_gear;     // Recommended 09G gear (D, S, M2..M5)
    char suggested_gear_str[8];
    bool gear_advisory_active;
    char gear_advisory_reason[64];

    // Pro V3.1 Live Weather & Road-Freeze Fusion (Open-Meteo via ESP32, OFF by default)
    bool    live_weather_valid;
    float   wx_temp_c;
    float   wx_precip_mm;
    uint8_t wx_wmo_code;
    float   wx_wind_kmh;
    bool    wx_freezing_precip;
    char    wx_summary_str[48];
} env_grade_state_t;

void env_grade_init(void);
void env_grade_cleanup(void);
void env_grade_update(float ambient_c, float baro_kpa, float gps_alt_m, float speed_mph,
                      vag_gear_t current_gear, float rotor_temp_f, float brake_bar, float dt_sec);
void env_grade_set_live_weather(bool valid, float temp_c, float precip_mm, uint8_t wmo_code, float wind_kmh);

void env_toggle_black_ice(void);
void env_set_black_ice_enabled(bool enabled);
bool env_is_black_ice_enabled(void);

void env_toggle_grade_advisor(void);
void env_set_grade_advisor_enabled(bool enabled);
bool env_is_grade_advisor_enabled(void);

void env_dismiss_alerts(void);

// Visual Elevation Strip + Suggested 09G Gear Overlay
void env_render_elevation_strip(float x, float y, float w, float h, float parallax_x, units_system_t units);

extern env_grade_state_t g_env_grade;

#ifdef __cplusplus
}
#endif

#endif // ENV_GRADE_ADVISOR_H
