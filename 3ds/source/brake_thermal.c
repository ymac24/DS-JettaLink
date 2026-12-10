#include "brake_thermal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

brake_thermal_state_t g_brake_thermal;

#define ROTOR_THERMAL_MASS 420.0f  // Jetta 2.5L 288mm front vented rotor thermal constant
#define BASE_COOLING_RATE 0.025f   // Natural convection coefficient

void brake_thermal_init(void) {
    memset(&g_brake_thermal, 0, sizeof(brake_thermal_state_t));
    g_brake_thermal.enabled = true;
    g_brake_thermal.rotor_temp_f = 75.0f; // Ambient start
    g_brake_thermal.rotor_temp_c = 24.0f;
    g_brake_thermal.peak_rotor_temp_f = 75.0f;
    g_brake_thermal.thermal_zone = BRAKE_TEMP_COLD;
    g_brake_thermal.brake_efficiency_ratio = 0.025f;
    g_brake_thermal.decel_efficiency_pct = 100.0f;
    g_brake_thermal.fade_alert = false;
    strncpy(g_brake_thermal.fade_warning_str, "Brakes Cold / Ready", 63);
}

void brake_thermal_cleanup(void) {
    // No dynamic memory required
}

void brake_thermal_toggle(void) {
    g_brake_thermal.enabled = !g_brake_thermal.enabled;
}

void brake_thermal_toggle_enabled(void) {
    brake_thermal_toggle();
}

void brake_thermal_set_enabled(bool enabled) {
    g_brake_thermal.enabled = enabled;
}

void brake_thermal_reset_peaks(void) {
    g_brake_thermal.peak_rotor_temp_f = g_brake_thermal.rotor_temp_f;
    g_brake_thermal.total_brake_energy_kj = 0.0f;
    g_brake_thermal.hard_braking_events = 0;
}

const brake_thermal_state_t* brake_thermal_get_state(void) {
    return &g_brake_thermal;
}

void brake_thermal_update(float brake_pressure_bar, float speed_mph, float lon_g_decel,
                          float ambient_temp_f, float dt_sec) {
    if (!g_brake_thermal.enabled) return;
    if (dt_sec <= 0.0f || dt_sec > 0.5f) dt_sec = 0.02f;
    if (ambient_temp_f < 0.0f) ambient_temp_f = 70.0f;

    // -------------------------------------------------------------------------
    // 1. Kinetic Braking Energy Heat Generation
    // -------------------------------------------------------------------------
    if (brake_pressure_bar > 3.0f && speed_mph > 3.0f) {
        // Power (Watts) = Force * Velocity
        float speed_ms = speed_mph * 0.44704f;
        float energy_rate_kj = (brake_pressure_bar * speed_ms * 0.18f); // kJ / sec
        g_brake_thermal.total_brake_energy_kj += energy_rate_kj * dt_sec;

        // Temperature rise on front vented discs
        float temp_rise_f = (energy_rate_kj * dt_sec * 12.0f);
        g_brake_thermal.rotor_temp_f += temp_rise_f;

        if (brake_pressure_bar > 35.0f) {
            g_brake_thermal.hard_braking_events++;
        }
    }

    // -------------------------------------------------------------------------
    // 2. Convective Cooling (Airflow across vented vanes)
    // -------------------------------------------------------------------------
    float temp_delta = g_brake_thermal.rotor_temp_f - ambient_temp_f;
    if (temp_delta > 0.0f) {
        // Cooling factor scales with vehicle forward speed (forced ventilation)
        float speed_airflow_mult = 1.0f + (speed_mph * 0.045f);
        float cooling_f = temp_delta * BASE_COOLING_RATE * speed_airflow_mult * dt_sec;
        g_brake_thermal.rotor_temp_f -= cooling_f;
    } else {
        g_brake_thermal.rotor_temp_f = ambient_temp_f;
    }

    // Peak tracking & Celsius conversion
    if (g_brake_thermal.rotor_temp_f > g_brake_thermal.peak_rotor_temp_f) {
        g_brake_thermal.peak_rotor_temp_f = g_brake_thermal.rotor_temp_f;
    }
    g_brake_thermal.rotor_temp_c = (g_brake_thermal.rotor_temp_f - 32.0f) / 1.8f;

    // -------------------------------------------------------------------------
    // 3. Thermal Zone & Brake Fade Determination
    // -------------------------------------------------------------------------
    if (g_brake_thermal.rotor_temp_f < 160.0f) {
        g_brake_thermal.thermal_zone = BRAKE_TEMP_COLD;
    } else if (g_brake_thermal.rotor_temp_f < 550.0f) {
        g_brake_thermal.thermal_zone = BRAKE_TEMP_OPTIMAL;
    } else if (g_brake_thermal.rotor_temp_f < 720.0f) {
        g_brake_thermal.thermal_zone = BRAKE_TEMP_WARM;
    } else {
        g_brake_thermal.thermal_zone = BRAKE_TEMP_FADE;
    }

    // Measure deceleration efficiency when braking hard
    if (brake_pressure_bar > 20.0f) {
        float abs_decel = fabsf(lon_g_decel);
        float instant_eff = abs_decel / brake_pressure_bar;
        g_brake_thermal.brake_efficiency_ratio = (g_brake_thermal.brake_efficiency_ratio * 0.90f) + (instant_eff * 0.10f);

        // Detect fade: Low decel despite high hydraulic pedal pressure & hot rotors
        if (g_brake_thermal.rotor_temp_f > 650.0f && g_brake_thermal.brake_efficiency_ratio < 0.015f) {
            g_brake_thermal.fade_warning_active = true;
            snprintf(g_brake_thermal.fade_warning_str, sizeof(g_brake_thermal.fade_warning_str),
                     "BRAKE FADE WARNING! Rotors %.0fF - Increase Stopping Distance", g_brake_thermal.rotor_temp_f);
        } else {
            g_brake_thermal.fade_warning_active = false;
        }
    } else if (g_brake_thermal.rotor_temp_f < 600.0f) {
        g_brake_thermal.fade_warning_active = false;
        if (g_brake_thermal.thermal_zone == BRAKE_TEMP_OPTIMAL) {
            strncpy(g_brake_thermal.fade_warning_str, "Optimal Friction Band (160-550F)", 63);
        } else if (g_brake_thermal.thermal_zone == BRAKE_TEMP_WARM) {
            strncpy(g_brake_thermal.fade_warning_str, "Warm Rotors (550-720F) - Heavy Load", 63);
        } else {
            strncpy(g_brake_thermal.fade_warning_str, "Cold Brakes - Warm-up required", 63);
        }
    }

    // Sync direct efficiency percentage & alert alias
    float eff_pct = (g_brake_thermal.brake_efficiency_ratio / 0.025f) * 100.0f;
    if (eff_pct > 100.0f) eff_pct = 100.0f;
    if (eff_pct < 15.0f) eff_pct = 15.0f;
    g_brake_thermal.decel_efficiency_pct = eff_pct;
    g_brake_thermal.fade_alert = g_brake_thermal.fade_warning_active;
}
