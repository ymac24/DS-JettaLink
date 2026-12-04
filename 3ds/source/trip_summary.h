#ifndef TRIP_SUMMARY_H
#define TRIP_SUMMARY_H

#include <3ds.h>
#include <citro2d.h>
#include <stdbool.h>
#include <stdint.h>
#include "theme.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    // STRICT DEFAULTS: BOTH OFF (User choices persisted in layout.cfg)
    bool  trip_summary_enabled;
    bool  last_parked_pin_enabled;

    // Live session tracking
    bool  engine_was_running;
    u64   trip_start_ms;
    u64   engine_off_since_ms;
    bool  shutdown_handled;

    float peak_ect_c;
    float peak_atf_c;
    float peak_oil_c;
    float peak_brake_f;
    float min_batt_v;

    // Snapshot shown on the 15-second Ignition-OFF Trip Summary Card
    bool     overlay_active;
    u64      overlay_until_ms;
    uint32_t final_duration_sec;
    float    final_distance_mi;
    float    final_avg_mpg;
    float    final_fuel_cost;

    // Last Parked GPS Pin (persisted to last_parked.cfg & synced to ESP32 /parked)
    bool  has_parked_pin;
    float parked_lat;
    float parked_lon;
    char  parked_time_str[32];
} trip_summary_state_t;

extern trip_summary_state_t g_trip_summary;

void trip_summary_init(void);
void trip_summary_cleanup(void);
void trip_summary_update(float rpm, float speed_mph, float ect_c, float atf_c, float oil_c,
                         float brake_f, float batt_v, float trip_dist_mi, float avg_mpg,
                         float fuel_cost, float lat, float lon, bool gps_fix);

void trip_summary_set_enabled(bool enabled);
void trip_summary_toggle(void);
bool trip_summary_is_enabled(void);

void trip_summary_set_parked_pin_enabled(bool enabled);
void trip_summary_toggle_parked_pin(void);
bool trip_summary_is_parked_pin_enabled(void);

void trip_summary_dismiss_overlay(void);
bool trip_summary_is_overlay_active(void);
void trip_summary_render_top(const theme_palette_t* pal);

bool trip_summary_save_parked_pin(void);
bool trip_summary_load_parked_pin(void);

#ifdef __cplusplus
}
#endif

#endif // TRIP_SUMMARY_H
