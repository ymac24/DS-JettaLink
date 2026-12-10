#ifndef BATTERY_MONITOR_H
#define BATTERY_MONITOR_H

#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BATT_RIPPLE_WINDOW 32

typedef enum {
    BATT_HEALTH_OPTIMAL = 0,
    BATT_HEALTH_AGING   = 1,
    BATT_HEALTH_WEAK    = 2,
    BATT_HEALTH_FAULT   = 3
} batt_health_grade_t;

typedef struct {
    bool enabled;

    float current_voltage_v;
    float resting_voltage_v;

    // Starter-Crank Voltage Sag Capture
    bool     crank_in_progress;
    bool     crank_captured;
    float    crank_min_voltage_v;
    uint32_t crank_start_ms;
    uint32_t crank_duration_ms;
    int      cca_health_pct;

    // Alternator Ripple & Regulator Monitor
    float v_ring[BATT_RIPPLE_WINDOW];
    int   v_ring_head;
    int   v_ring_count;
    float avg_charge_voltage_v;
    float ripple_mv;

    bool ripple_fault;      // > 450 mV peak-to-peak diode ripple
    bool undercharge_fault; // < 13.2 V at >= 1200 RPM
    bool overcharge_fault;  // > 15.1 V regulator fault
    bool alert_active;
    bool alert_dismissed;

    batt_health_grade_t health_grade;
    char status_str[64];
} battery_monitor_state_t;

void battery_monitor_init(void);
void battery_monitor_cleanup(void);
void battery_monitor_update(float ecu_voltage_v, float rpm, uint8_t lights_mask,
                            float ac_load_nm, float dt_sec);

void battery_monitor_toggle(void);
void battery_monitor_set_enabled(bool enabled);
bool battery_monitor_is_enabled(void);
void battery_monitor_dismiss_alert(void);

extern battery_monitor_state_t g_battery_monitor;

#ifdef __cplusplus
}
#endif

#endif // BATTERY_MONITOR_H
