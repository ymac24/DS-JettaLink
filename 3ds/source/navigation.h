#ifndef NAVIGATION_H
#define NAVIGATION_H

#include <3ds.h>
#include <citro2d.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MAX_ROUTE_WAYPOINTS 128
#define MAX_SEARCH_RESULTS  6

typedef enum {
    NAV_MANEUVER_NONE = 0,
    NAV_MANEUVER_STRAIGHT,
    NAV_MANEUVER_SLIGHT_RIGHT,
    NAV_MANEUVER_RIGHT,
    NAV_MANEUVER_SHARP_RIGHT,
    NAV_MANEUVER_SLIGHT_LEFT,
    NAV_MANEUVER_LEFT,
    NAV_MANEUVER_SHARP_LEFT,
    NAV_MANEUVER_UTURN,
    NAV_MANEUVER_ROUNDABOUT,
    NAV_MANEUVER_ARRIVED
} nav_maneuver_t;

typedef struct {
    float lat;
    float lon;
    char street_name[48];
    nav_maneuver_t maneuver;
    float distance_m;
} nav_step_t;

typedef struct {
    char title[64];
    char address_full[96];
    float lat;
    float lon;
} nav_search_result_t;

typedef struct {
    bool is_navigating;
    char destination_name[64];
    float dest_lat;
    float dest_lon;

    // Active trip progress
    int current_step_index;
    int total_steps;
    nav_step_t steps[MAX_ROUTE_WAYPOINTS];
    float distance_to_next_turn_m;
    float total_distance_remaining_m;
    uint32_t eta_seconds_remaining;

    // Map Tile state
    int map_zoom; // Default 15
    bool tile_loaded;
    char current_tile_path[128];

    // Hotspot OTA Update State
    bool ota_updating;
    char ota_status[64];
} navigation_state_t;

void nav_init(void);
void nav_cleanup(void);
void nav_update(void); // Call each frame

// Offline Address Search (Method 3)
int nav_search_address_offline(const char* query, nav_search_result_t* out_results, int max_results);
bool nav_start_route_to(float dest_lat, float dest_lon, const char* name);
void nav_cancel_route(void);

// Hotspot OTA Update
bool nav_trigger_hotspot_ota_update(const char* query);

// Renderers
void nav_render_top_map(float x, float y, float w, float h, float scale);
void nav_render_turn_banner(float x, float y, float w, float h);

const char* nav_get_maneuver_text(nav_maneuver_t m);
extern navigation_state_t g_nav;

#ifdef __cplusplus
}
#endif

#endif // NAVIGATION_H
