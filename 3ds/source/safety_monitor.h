#ifndef SAFETY_MONITOR_H
#define SAFETY_MONITOR_H

#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Camera types
typedef enum {
    CAMERA_SPEED = 0,
    CAMERA_RED_LIGHT = 1,
    CAMERA_COMBINED = 2,
    CAMERA_SPEED_TRAP = 3
} camera_type_t;

// Speed Camera / Red Light Camera entry
typedef struct {
    float lat;
    float lon;
    camera_type_t type;
    int speed_limit_mph;
    char name[32];
} camera_entry_t;

// Active camera alert state
typedef struct {
    bool active;
    camera_type_t type;
    int speed_limit_mph;
    float distance_feet;
    float bearing_deg;
    bool over_speed;
    char name[32];
} active_camera_alert_t;

// Tire Pressure / Tread Imbalance Data (ABS passive monitoring)
typedef struct {
    bool enabled;                  // MUST default to FALSE per user specification
    bool calibrated;
    
    // Baseline calibration factors (nominally 1.0f)
    float baseline_fl;
    float baseline_fr;
    float baseline_rl;
    float baseline_rr;
    
    // Live deviation percentage (+/- %)
    float dev_fl;
    float dev_fr;
    float dev_rl;
    float dev_rr;

    // Imbalance alerts
    bool alert_fl;
    bool alert_fr;
    bool alert_rl;
    bool alert_rr;
    bool severe_imbalance;

    uint32_t calibration_samples;
    float sum_fl, sum_fr, sum_rl, sum_rr;
} tire_monitor_t;

// Safety Subsystem State
typedef struct {
    bool camera_alerts_enabled;
    active_camera_alert_t active_alert;
    tire_monitor_t tire_monitor;
    
    // Sound alert timing
    uint32_t last_chime_time;
    bool chime_sounding;
} safety_monitor_state_t;

void safety_monitor_init(void);
void safety_monitor_cleanup(void);
void safety_monitor_update(float lat, float lon, float current_speed_mph, float heading_deg,
                          float ws_fl, float ws_fr, float ws_rl, float ws_rr, float steering_deg);

// Camera Database Controls
void safety_camera_toggle(void);
int  safety_camera_load_sd(const char* filepath);
const active_camera_alert_t* safety_get_active_alert(void);

// Tire Monitor Controls (ABS-based differential analysis)
void safety_tire_toggle(void);
void safety_tire_start_calibration(void);
void safety_tire_set_enabled(bool enabled);
const tire_monitor_t* safety_get_tire_state(void);

extern safety_monitor_state_t g_safety;

#ifdef __cplusplus
}
#endif

#endif // SAFETY_MONITOR_H
