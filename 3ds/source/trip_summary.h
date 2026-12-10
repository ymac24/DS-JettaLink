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

typedef enum {
    TRIP_CAT_NONE     = 0,
    TRIP_CAT_COMMUTE  = 1,
    TRIP_CAT_ERRANDS  = 2,
    TRIP_CAT_ROADTRIP = 3,
    TRIP_CAT_SPIRITED = 4,
    TRIP_CAT_COUNT    = 5
} trip_category_t;

typedef struct {
    // STRICT DEFAULTS: ALL OPT-INS OFF (User choices persisted in layout.cfg)
    bool  trip_summary_enabled;
    bool  last_parked_pin_enabled;
    bool  startup_trip_prompt_enabled; // V3.15: Select trip category on each car fire-up (OFF default)

    // Startup Trip Selector state
    bool    startup_prompt_active;
    uint8_t active_trip_cat;
    char    active_trip_name[24];
    bool    trip_ended_pin_ready;
    char    maps_pin_status[56];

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

// V3.15 Startup Trip Selector & On-Request Google Maps Phone Push
void trip_summary_set_startup_prompt_enabled(bool enabled);
void trip_summary_toggle_startup_prompt(void);
bool trip_summary_is_startup_prompt_enabled(void);
void trip_summary_open_trip_selector(void);
void trip_summary_select_trip(trip_category_t cat);
void trip_summary_dismiss_trip_selector(void);
bool trip_summary_is_startup_prompt_active(void);
const char* trip_summary_get_cat_name(trip_category_t cat);
bool trip_summary_send_maps_pin_to_phone(float cur_lat, float cur_lon, bool gps_fix, bool show_qr);

void trip_summary_dismiss_overlay(void);
bool trip_summary_is_overlay_active(void);
void trip_summary_render_top(const theme_palette_t* pal);

bool trip_summary_save_parked_pin(void);
bool trip_summary_load_parked_pin(void);

#ifdef __cplusplus
}
#endif

#endif // TRIP_SUMMARY_H
