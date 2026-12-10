#include "powertrain_health.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

powertrain_health_state_t g_powertrain_health;

static float s_last_rpm = 0.0f;
static int   s_last_gear = 0;
static uint32_t s_last_shift_time = 0;

void powertrain_health_init(void) {
    memset(&g_powertrain_health, 0, sizeof(powertrain_health_state_t));

    // Default: Enabled (all can be toggled by user and state saved)
    g_powertrain_health.shift_analyzer_enabled  = true;
    g_powertrain_health.carbon_check_enabled   = true;
    g_powertrain_health.octane_meter_enabled   = true;
    g_powertrain_health.cold_protection_enabled = true;

    g_powertrain_health.carbon_check.idle_map_kpa_avg = 27.0f;
    strncpy(g_powertrain_health.carbon_check.status_message, "Idle MAP 27.0 kPa - Healthy Vacuum", 63);

    g_powertrain_health.octane_meter.estimated_octane_rating = 93;
    strncpy(g_powertrain_health.octane_meter.octane_status_str, "93 Octane Optimal - 0.0 deg retard", 63);

    strncpy(g_powertrain_health.cold_protection.cold_warning_str, "Fluids Warm - Full Power Ready", 63);
}

void powertrain_health_cleanup(void) {
    // No dynamic memory required
}

void powertrain_health_toggle_shift_analyzer(void) {
    g_powertrain_health.shift_analyzer_enabled = !g_powertrain_health.shift_analyzer_enabled;
}

void powertrain_health_toggle_carbon_check(void) {
    g_powertrain_health.carbon_check_enabled = !g_powertrain_health.carbon_check_enabled;
}

void powertrain_health_toggle_octane_meter(void) {
    g_powertrain_health.octane_meter_enabled = !g_powertrain_health.octane_meter_enabled;
}

void powertrain_health_toggle_cold_protection(void) {
    g_powertrain_health.cold_protection_enabled = !g_powertrain_health.cold_protection_enabled;
}

void powertrain_health_set_shift_analyzer_enabled(bool enabled) {
    g_powertrain_health.shift_analyzer_enabled = enabled;
}

void powertrain_health_set_carbon_check_enabled(bool enabled) {
    g_powertrain_health.carbon_check_enabled = enabled;
}

void powertrain_health_set_octane_meter_enabled(bool enabled) {
    g_powertrain_health.octane_meter_enabled = enabled;
}

void powertrain_health_set_cold_protection_enabled(bool enabled) {
    g_powertrain_health.cold_protection_enabled = enabled;
}

const powertrain_health_state_t* powertrain_health_get_state(void) {
    return &g_powertrain_health;
}

void powertrain_health_update(float rpm, float throttle_pct, float map_kpa, float baro_kpa,
                              int current_gear, int target_gear, float ect_c, float atf_c,
                              float speed_mph, float cyl_knock[5], float ac_pressure_bar,
                              float dt_sec) {
    u32 now_ms = osGetTime();

    // -------------------------------------------------------------------------
    // 1. 09G Transmission Shift Flare & Solenoid Wear Analyzer
    // -------------------------------------------------------------------------
    if (g_powertrain_health.shift_analyzer_enabled) {
        shift_flare_state_t* sf = &g_powertrain_health.shift_flare;

        // Detect commanded shift start
        if (target_gear != current_gear && target_gear > 0 && !sf->shift_in_progress) {
            sf->shift_in_progress = true;
            sf->last_shift_start_ms = now_ms;
            sf->from_gear = current_gear;
            sf->to_gear = target_gear;
            sf->rpm_flare_amount = 0.0f;
            s_last_rpm = rpm;
        }

        // Track RPM flare during shift
        if (sf->shift_in_progress) {
            if (rpm > s_last_rpm && sf->to_gear > sf->from_gear) { // Upshift flare
                float flare = rpm - s_last_rpm;
                if (flare > sf->rpm_flare_amount) sf->rpm_flare_amount = flare;
            }

            // Check if shift completed
            if (current_gear == sf->to_gear || (now_ms - sf->last_shift_start_ms > 2000)) {
                sf->shift_duration_ms = now_ms - sf->last_shift_start_ms;
                sf->shift_in_progress = false;

                if (sf->shift_duration_ms > sf->max_flare_duration_ms) {
                    sf->max_flare_duration_ms = sf->shift_duration_ms;
                }

                // If upshift takes > 250ms or RPM flared > 180 RPM, flag valve body solenoid wear
                if ((sf->shift_duration_ms > 250 || sf->rpm_flare_amount > 180.0f) && sf->to_gear > sf->from_gear) {
                    sf->flare_detected = true;
                    sf->flare_count++;

                    if ((sf->from_gear == 2 && sf->to_gear == 3) || (sf->from_gear == 3 && sf->to_gear == 4)) {
                        snprintf(sf->shift_solenoid_warning, sizeof(sf->shift_solenoid_warning),
                                 "09G Flare: %d->%d (%lums) - Check N90/N92 Solenoid",
                                 sf->from_gear, sf->to_gear, (unsigned long)sf->shift_duration_ms);
                    } else {
                        snprintf(sf->shift_solenoid_warning, sizeof(sf->shift_solenoid_warning),
                                 "09G Shift Lag: %d->%d (%lums) - Check Fluid / K1 Clutch",
                                 sf->from_gear, sf->to_gear, (unsigned long)sf->shift_duration_ms);
                    }
                } else {
                    sf->flare_detected = false;
                }
            }
        }
    }

    // -------------------------------------------------------------------------
    // 2. 07K Carbon Buildup & Vacuum Leak Idle Check
    // -------------------------------------------------------------------------
    if (g_powertrain_health.carbon_check_enabled) {
        carbon_check_state_t* cc = &g_powertrain_health.carbon_check;

        // Sample when warm (ECT > 75°C), stationary, in Park/Neutral, with A/C off
        if (speed_mph < 1.0f && rpm > 580.0f && rpm < 780.0f && ect_c > 75.0f && ac_pressure_bar < 14.0f) {
            cc->idle_map_kpa_avg = (cc->idle_map_kpa_avg * 0.98f) + (map_kpa * 0.02f);
            cc->idle_samples++;

            if (cc->idle_samples > 100) {
                if (cc->idle_map_kpa_avg > 34.0f) {
                    cc->vacuum_leak_warning = true;
                    cc->carbon_warning = true;
                    snprintf(cc->status_message, sizeof(cc->status_message),
                             "WARN: Idle MAP %.1f kPa - Check PCV / Carbon", cc->idle_map_kpa_avg);
                } else if (cc->idle_map_kpa_avg > 30.5f) {
                    cc->vacuum_leak_warning = false;
                    cc->carbon_warning = true;
                    snprintf(cc->status_message, sizeof(cc->status_message),
                             "NOTICE: Mild Carbon Buildup (%.1f kPa)", cc->idle_map_kpa_avg);
                } else {
                    cc->vacuum_leak_warning = false;
                    cc->carbon_warning = false;
                    snprintf(cc->status_message, sizeof(cc->status_message),
                             "HEALTHY: Idle MAP %.1f kPa (Optimal Vacuum)", cc->idle_map_kpa_avg);
                }
            }
        }
    }

    // -------------------------------------------------------------------------
    // 3. 5-Cylinder Octane & Knock Adaptation Meter
    // -------------------------------------------------------------------------
    if (g_powertrain_health.octane_meter_enabled) {
        octane_meter_state_t* om = &g_powertrain_health.octane_meter;

        // Evaluate under load (throttle > 35%, RPM > 2200)
        if (throttle_pct > 35.0f && rpm > 2200.0f) {
            float sum = 0.0f;
            float max_val = 0.0f;
            int max_idx = 0;

            for (int i = 0; i < 5; i++) {
                sum += cyl_knock[i];
                if (cyl_knock[i] > max_val) {
                    max_val = cyl_knock[i];
                    max_idx = i + 1;
                }
            }

            om->avg_timing_pull_deg = (om->avg_timing_pull_deg * 0.90f) + ((sum / 5.0f) * 0.10f);
            om->max_cyl_knock_deg = max_val;
            om->worst_cylinder = max_idx;

            // Detect if a single cylinder is abnormal while others are zero
            if (max_val > 4.0f && (sum - max_val) < 1.5f) {
                om->isolated_cylinder_issue = true;
                snprintf(om->octane_status_str, sizeof(om->octane_status_str),
                         "Cyl %d Knock Spike (%.1f deg) - Check Plug/Coil", max_idx, max_val);
            } else {
                om->isolated_cylinder_issue = false;
                if (om->avg_timing_pull_deg > 3.5f) {
                    om->estimated_octane_rating = 87;
                    snprintf(om->octane_status_str, sizeof(om->octane_status_str),
                             "87 Octane Detected (-%.1f deg pull)", om->avg_timing_pull_deg);
                } else if (om->avg_timing_pull_deg > 1.2f) {
                    om->estimated_octane_rating = 91;
                    snprintf(om->octane_status_str, sizeof(om->octane_status_str),
                             "91 Octane Good (-%.1f deg pull)", om->avg_timing_pull_deg);
                } else {
                    om->estimated_octane_rating = 93;
                    snprintf(om->octane_status_str, sizeof(om->octane_status_str),
                             "93 Octane Optimal (0.0 deg retard)");
                }
            }
        }
    }

    // -------------------------------------------------------------------------
    // 4. Cold Protection Limiter / Advisory
    // -------------------------------------------------------------------------
    if (g_powertrain_health.cold_protection_enabled) {
        cold_protection_state_t* cp = &g_powertrain_health.cold_protection;

        float ect_f = ect_c * 1.8f + 32.0f;
        float atf_f = atf_c * 1.8f + 32.0f;

        if (ect_f < 160.0f || atf_f < 140.0f) {
            cp->is_cold = true;
            cp->max_advised_rpm = 3200.0f;
            cp->max_advised_throttle_pct = 40.0f;

            cp->rev_limit_exceeded = (rpm > cp->max_advised_rpm);
            cp->throttle_limit_exceeded = (throttle_pct > cp->max_advised_throttle_pct);

            if (cp->rev_limit_exceeded || cp->throttle_limit_exceeded) {
                snprintf(cp->cold_warning_str, sizeof(cp->cold_warning_str),
                         "COLD FLUIDS (ECT:%.0fF ATF:%.0fF) - Keep revs < 3200!", ect_f, atf_f);
            } else {
                snprintf(cp->cold_warning_str, sizeof(cp->cold_warning_str),
                         "Warming Up (ECT:%.0fF ATF:%.0fF) - Driving gentle", ect_f, atf_f);
            }
        } else {
            cp->is_cold = false;
            cp->rev_limit_exceeded = false;
            cp->throttle_limit_exceeded = false;
            strncpy(cp->cold_warning_str, "Fluids Warm - Full 07K Power Available", 63);
        }
    }

    // -------------------------------------------------------------------------
    // 5. Synchronize Direct Access Aliases for UI & Top-Screen Overlays
    // -------------------------------------------------------------------------
    float baro = (baro_kpa > 10.0f) ? baro_kpa : 101.325f;
    float vac_kpa = baro - g_powertrain_health.carbon_check.idle_map_kpa_avg;
    if (vac_kpa < 0.0f) vac_kpa = 0.0f;
    g_powertrain_health.idle_vacuum_inhg = vac_kpa * 0.2953f; // kPa to inHg
    g_powertrain_health.carbon_buildup_flag = g_powertrain_health.carbon_check.carbon_warning;

    g_powertrain_health.estimated_octane_rating = g_powertrain_health.octane_meter.estimated_octane_rating;
    g_powertrain_health.global_knock_retard_deg = g_powertrain_health.octane_meter.avg_timing_pull_deg;

    g_powertrain_health.cold_protection_active = g_powertrain_health.cold_protection.is_cold;
    g_powertrain_health.cold_warning_trigger = g_powertrain_health.cold_protection.rev_limit_exceeded ||
                                              g_powertrain_health.cold_protection.throttle_limit_exceeded;

    g_powertrain_health.last_flare.warning_active = g_powertrain_health.shift_flare.flare_detected;
    g_powertrain_health.last_flare.gear_from = g_powertrain_health.shift_flare.from_gear;
    g_powertrain_health.last_flare.gear_to = g_powertrain_health.shift_flare.to_gear;
    g_powertrain_health.last_flare.duration_ms = g_powertrain_health.shift_flare.shift_duration_ms;
    g_powertrain_health.last_flare.solenoid_warning = (g_powertrain_health.shift_flare.from_gear == 2) ? 90 : 92;
}
