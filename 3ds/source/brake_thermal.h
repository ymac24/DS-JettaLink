#ifndef BRAKE_THERMAL_H
#define BRAKE_THERMAL_H

#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BRAKE_TEMP_COLD = 0,     // < 150°F (Sub-optimal friction)
    BRAKE_TEMP_OPTIMAL = 1,  // 150°F - 550°F (Peak stopping power)
    BRAKE_TEMP_WARM = 2,     // 550°F - 750°F (Elevated thermal load)
    BRAKE_TEMP_FADE = 3      // > 750°F (Critical fade / boiling fluid risk)
} brake_thermal_zone_t;

typedef struct {
    bool enabled;                     // User preference toggle (persisted)
    
    // Live Thermal State
    float rotor_temp_f;              // Estimated Front Rotor Disc Temp (°F)
    float rotor_temp_c;              // (°C)
    float peak_rotor_temp_f;
    brake_thermal_zone_t thermal_zone;

    // Fade Detection
    float brake_efficiency_ratio;    // Decel G / Brake Pressure Bar
    float decel_efficiency_pct;      // Normalized deceleration efficiency percentage (0-100%)
    bool  fade_warning_active;
    bool  fade_alert;                // Alias for fade_warning_active
    char  fade_warning_str[64];

    // Cumulative Work
    float total_brake_energy_kj;
    uint32_t hard_braking_events;
} brake_thermal_state_t;

void brake_thermal_init(void);
void brake_thermal_cleanup(void);
void brake_thermal_update(float brake_pressure_bar, float speed_mph, float lon_g_decel,
                          float ambient_temp_f, float dt_sec);

// Controls
void brake_thermal_toggle(void);
void brake_thermal_toggle_enabled(void);
void brake_thermal_set_enabled(bool enabled);
void brake_thermal_reset_peaks(void);

const brake_thermal_state_t* brake_thermal_get_state(void);

extern brake_thermal_state_t g_brake_thermal;

#ifdef __cplusplus
}
#endif

#endif // BRAKE_THERMAL_H
