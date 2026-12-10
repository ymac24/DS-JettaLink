#include "battery_monitor.h"
#include "sound_synth.h"
#include "audio_player.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

battery_monitor_state_t g_battery_monitor;

static bool s_prev_batt_alert = false;

void battery_monitor_init(void) {
    memset(&g_battery_monitor, 0, sizeof(g_battery_monitor));
    g_battery_monitor.enabled = true;
    g_battery_monitor.current_voltage_v = 14.2f;
    g_battery_monitor.resting_voltage_v = 12.6f;
    g_battery_monitor.crank_min_voltage_v = 10.8f;
    g_battery_monitor.cca_health_pct = 96;
    g_battery_monitor.avg_charge_voltage_v = 14.2f;
    g_battery_monitor.ripple_mv = 45.0f;
    g_battery_monitor.health_grade = BATT_HEALTH_OPTIMAL;
    s_prev_batt_alert = false;
    strncpy(g_battery_monitor.status_str, "14.2V Optimal (CCA 96%)", sizeof(g_battery_monitor.status_str) - 1);
}

void battery_monitor_cleanup(void) {
    // No dynamic resources
}

void battery_monitor_toggle(void) {
    g_battery_monitor.enabled = !g_battery_monitor.enabled;
    if (!g_battery_monitor.enabled) {
        g_battery_monitor.alert_active = false;
    }
}

void battery_monitor_set_enabled(bool enabled) {
    g_battery_monitor.enabled = enabled;
    if (!enabled) {
        g_battery_monitor.alert_active = false;
    }
}

bool battery_monitor_is_enabled(void) {
    return g_battery_monitor.enabled;
}

void battery_monitor_dismiss_alert(void) {
    g_battery_monitor.alert_dismissed = true;
}

static int map_crank_to_cca(float min_v) {
    if (min_v >= 10.5f) return 96;
    if (min_v >= 10.0f) return 78 + (int)((min_v - 10.0f) * 36.0f);
    if (min_v >= 9.6f)  return 55 + (int)((min_v - 9.6f) * 57.5f);
    if (min_v >= 9.0f)  return 20 + (int)((min_v - 9.0f) * 58.3f);
    return 15;
}

void battery_monitor_update(float ecu_voltage_v, float rpm, uint8_t lights_mask,
                            float ac_load_nm, float dt_sec) {
    (void)lights_mask;
    (void)ac_load_nm;
    (void)dt_sec;

    if (!g_battery_monitor.enabled) {
        g_battery_monitor.alert_active = false;
        s_prev_batt_alert = false;
        strncpy(g_battery_monitor.status_str, "Battery Monitor OFF", sizeof(g_battery_monitor.status_str) - 1);
        return;
    }

    if (ecu_voltage_v < 5.0f || ecu_voltage_v > 18.0f) {
        return; // Ignore invalid frame glitches
    }

    g_battery_monitor.current_voltage_v = ecu_voltage_v;
    u32 now_ms = osGetTime();

    // 1. Key-ON Engine-OFF Resting Voltage
    if (rpm < 80.0f) {
        g_battery_monitor.resting_voltage_v = ecu_voltage_v;
        g_battery_monitor.crank_in_progress = false;
        g_battery_monitor.ripple_fault = false;
        g_battery_monitor.undercharge_fault = false;
        g_battery_monitor.overcharge_fault = false;
    }
    // 2. Starter-Crank Voltage Sag Capture (80 <= RPM < 650)
    else if (rpm >= 80.0f && rpm < 650.0f) {
        if (!g_battery_monitor.crank_in_progress) {
            g_battery_monitor.crank_in_progress = true;
            g_battery_monitor.crank_start_ms = now_ms;
            g_battery_monitor.crank_min_voltage_v = ecu_voltage_v;
            g_battery_monitor.alert_dismissed = false;
        } else {
            if (ecu_voltage_v < g_battery_monitor.crank_min_voltage_v) {
                g_battery_monitor.crank_min_voltage_v = ecu_voltage_v;
            }
        }
        g_battery_monitor.crank_duration_ms = now_ms - g_battery_monitor.crank_start_ms;
        g_battery_monitor.cca_health_pct = map_crank_to_cca(g_battery_monitor.crank_min_voltage_v);
    }
    // 3. Running Alternator Ripple & Voltage Regulator Check (RPM >= 650)
    else {
        if (g_battery_monitor.crank_in_progress) {
            g_battery_monitor.crank_in_progress = false;
            g_battery_monitor.crank_captured = true;
            g_battery_monitor.crank_duration_ms = now_ms - g_battery_monitor.crank_start_ms;
            g_battery_monitor.cca_health_pct = map_crank_to_cca(g_battery_monitor.crank_min_voltage_v);
        }

        // Push into 32-sample voltage window (~0.64s at 50Hz)
        g_battery_monitor.v_ring[g_battery_monitor.v_ring_head] = ecu_voltage_v;
        g_battery_monitor.v_ring_head = (g_battery_monitor.v_ring_head + 1) % BATT_RIPPLE_WINDOW;
        if (g_battery_monitor.v_ring_count < BATT_RIPPLE_WINDOW) {
            g_battery_monitor.v_ring_count++;
        }

        float sum_v = 0.0f;
        float min_v = 99.0f;
        float max_v = 0.0f;
        for (int i = 0; i < g_battery_monitor.v_ring_count; i++) {
            float v = g_battery_monitor.v_ring[i];
            sum_v += v;
            if (v < min_v) min_v = v;
            if (v > max_v) max_v = v;
        }

        if (g_battery_monitor.v_ring_count > 0) {
            g_battery_monitor.avg_charge_voltage_v = sum_v / (float)g_battery_monitor.v_ring_count;
            g_battery_monitor.ripple_mv = (max_v - min_v) * 1000.0f;
        }

        g_battery_monitor.ripple_fault = (g_battery_monitor.v_ring_count >= 12 && g_battery_monitor.ripple_mv > 450.0f);
        g_battery_monitor.undercharge_fault = (rpm >= 1200.0f && g_battery_monitor.avg_charge_voltage_v < 13.2f);
        g_battery_monitor.overcharge_fault = (g_battery_monitor.avg_charge_voltage_v > 15.1f);
    }

    // 4. Overall Grade & Alert Logic
    bool weak_crank = (g_battery_monitor.crank_captured && g_battery_monitor.crank_min_voltage_v < 9.6f);
    if (g_battery_monitor.ripple_fault || g_battery_monitor.undercharge_fault || g_battery_monitor.overcharge_fault) {
        g_battery_monitor.health_grade = BATT_HEALTH_FAULT;
        g_battery_monitor.alert_active = true;
    } else if (weak_crank || (rpm < 80.0f && g_battery_monitor.resting_voltage_v < 11.9f)) {
        g_battery_monitor.health_grade = BATT_HEALTH_WEAK;
        g_battery_monitor.alert_active = true;
    } else if (g_battery_monitor.cca_health_pct < 80) {
        g_battery_monitor.health_grade = BATT_HEALTH_AGING;
        g_battery_monitor.alert_active = false;
    } else {
        g_battery_monitor.health_grade = BATT_HEALTH_OPTIMAL;
        g_battery_monitor.alert_active = false;
        g_battery_monitor.alert_dismissed = false;
    }

    if (g_battery_monitor.overcharge_fault) {
        snprintf(g_battery_monitor.status_str, sizeof(g_battery_monitor.status_str),
                 "OVERCHARGE %.1fV! REGULATOR FAULT", g_battery_monitor.avg_charge_voltage_v);
    } else if (g_battery_monitor.undercharge_fault) {
        snprintf(g_battery_monitor.status_str, sizeof(g_battery_monitor.status_str),
                 "ALT UNDERCHARGE %.1fV (<13.2V)", g_battery_monitor.avg_charge_voltage_v);
    } else if (g_battery_monitor.ripple_fault) {
        snprintf(g_battery_monitor.status_str, sizeof(g_battery_monitor.status_str),
                 "ALT DIODE RIPPLE %.0fmV!", g_battery_monitor.ripple_mv);
    } else if (weak_crank) {
        snprintf(g_battery_monitor.status_str, sizeof(g_battery_monitor.status_str),
                 "WEAK BATTERY: CRANK %.1fV (CCA %d%%)", g_battery_monitor.crank_min_voltage_v, g_battery_monitor.cca_health_pct);
    } else {
        snprintf(g_battery_monitor.status_str, sizeof(g_battery_monitor.status_str),
                 "%.1fV | RIP %.0fmV | CRK %.1fV (%d%%)",
                 g_battery_monitor.current_voltage_v, g_battery_monitor.ripple_mv,
                 g_battery_monitor.crank_min_voltage_v, g_battery_monitor.cca_health_pct);
    }

    if (g_battery_monitor.alert_active && !g_battery_monitor.alert_dismissed && !s_prev_batt_alert) {
        synth_trigger_driver_alert(DRIVER_ALERT_POWERTRAIN);
        audio_duck_start();
    }
    s_prev_batt_alert = (g_battery_monitor.alert_active && !g_battery_monitor.alert_dismissed);
}
