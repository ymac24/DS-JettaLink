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

// Pro V2.4 3-Tier Turn Callout & Safety Alert Types
typedef enum {
    NAV_CALLOUT_NONE = 0,
    NAV_CALLOUT_POST_INSTRUCTION = 1, // Immediately after executing/passing a turn
    NAV_CALLOUT_2MILE_ADVANCE    = 2, // 2 miles before turn if leg >= 2.5 miles (4000m)
    NAV_CALLOUT_5SEC_BRAKE_PREP  = 3, // 5 seconds before deceleration point based on speed & curvature
    NAV_CALLOUT_CAMERA_ALERT     = 4, // Speed camera or red light camera alert
    NAV_CALLOUT_OVERSPEED_ALERT  = 5  // Posted limit or corner entry overspeed warning
} nav_callout_type_t;

// Audio Descriptiveness / Verbosity Levels (Pro V2.4)
typedef enum {
    NAV_VERBOSITY_DETAILED = 0,    // Level 3: Detailed instructions (maneuvers, street names, distances, feedback)
    NAV_VERBOSITY_STANDARD = 1,    // Level 2: Standard concise instructions
    NAV_VERBOSITY_MINIMAL  = 2,    // Level 1: Minimal cues (bare maneuvers and immediate proximity only)
    NAV_VERBOSITY_ALERTS_ONLY = 3, // Alerts Only: Routine turn voice muted; only critical alerts, chimes & overspeed
    NAV_VERBOSITY_MUTED    = 4     // No Navigation Audio: Navigation audio completely muted
} nav_verbosity_t;

typedef struct {
    nav_callout_type_t active_type;
    char text[128];               // Full readable phrase & accessibility closed caption
    uint32_t trigger_timestamp_ms;// When callout triggered
    float duration_sec;           // On-screen accessibility banner duration
    bool is_active;               // Currently active
} nav_callout_event_t;

// Corner Entry Speed Advisory Structure (Pro V2.4)
typedef struct {
    bool  active;                       // True if upcoming curve advisory is active
    bool  curve_detected;              // Alias for active
    float distance_to_apex_m;          // Distance to curve apex in meters
    float distance_to_curve_ft;        // Distance to curve in feet
    float advised_entry_speed_mph;     // Physics-advised safe corner entry speed (0.65G chassis limit)
    float curve_radius_m;              // Curvature radius in meters
    float curve_radius_meters;         // Curvature radius in meters (alias)
    float apex_lat;                    // Apex GPS Latitude
    float apex_lon;                    // Apex GPS Longitude
    float curve_apex_lat;              // Apex GPS Latitude (alias)
    float curve_apex_lon;              // Apex GPS Longitude (alias)
    int   direction;                   // -1: Left, +1: Right
    int   turn_direction;              // -1: Left, +1: Right (alias)
    bool  overspeed_approaching;       // True if current speed > advised + 5 MPH
    char  curve_name[32];              // Name / street of curve
} corner_advisory_t;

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
    int turn_direction; // -1: Left, +1: Right, 0: Straight

    // Map Tile state
    int map_zoom; // Default 15
    bool tile_loaded;
    char current_tile_path[128];

    // Hotspot OTA Update State
    bool ota_updating;
    char ota_status[64];

    // Corner Entry Speed Advisory (On-Map Feature)
    bool corner_advisory_enabled;
    corner_advisory_t active_curve;

    // Pro V2.4 3-Tier Callout Tracking & Physics
    bool  callout_post_step_done;
    bool  callout_2mile_done;
    bool  callout_5sec_brake_done;
    float current_step_total_dist_m; // Length of current route segment in meters
    float seconds_to_brake_start;    // Physics: time in seconds before braking must begin
    float braking_dist_needed_m;     // Physics: distance required to decelerate to turn entry speed
    nav_callout_event_t active_callout;

    // Pro V2.4 Accessibility & Voice Callout Preferences (persisted in layout.cfg)
    bool            voice_prompts_enabled;      // Audio callouts and chime cues enabled
    nav_verbosity_t verbosity;                  // Audio descriptiveness level (Detailed, Standard, Minimal, Alerts Only)
    bool            turn_speed_advisory_enabled;// Separate switch: speak and show turn entry speed
    bool            accessibility_high_contrast;// High-contrast large-type visual mode
    float           accessibility_font_scale;  // Visual font scaling multiplier (1.0x - 1.5x)

    // Pro V2.4 Perspective Map Camera & Speed Auto-Zoom Options
    bool            perspective_3d_map_enabled; // True 3D perspective tilted map camera option
    bool            speed_auto_zoom_enabled;    // Dynamic speed-based map zoom option
    float           auto_zoom_scale;            // Eased zoom multiplier (0.68x - 1.35x)
} navigation_state_t;

void nav_init(void);
void nav_cleanup(void);
void nav_update(void); // Call each frame

// Turn Callout & Accessibility Controls (Pro V2.4)
void nav_trigger_callout(nav_callout_type_t type, const char* phrase);
const nav_callout_event_t* nav_get_active_callout(void);
void nav_dismiss_active_callout(void);
void nav_toggle_voice_prompts(void);
void nav_set_voice_prompts_enabled(bool enabled);
void nav_cycle_verbosity(void);
void nav_set_verbosity(nav_verbosity_t v);
nav_verbosity_t nav_get_verbosity(void);
const char* nav_get_verbosity_name(nav_verbosity_t v);

void nav_toggle_turn_speed_advisory(void);
void nav_set_turn_speed_advisory_enabled(bool enabled);
bool nav_is_turn_speed_advisory_enabled(void);

void nav_toggle_accessibility_contrast(void);
void nav_set_accessibility_contrast(bool enabled);

// Offline Address Search (Method 3)
int nav_search_address_offline(const char* query, nav_search_result_t* out_results, int max_results);
bool nav_start_route_to(float dest_lat, float dest_lon, const char* name);
void nav_cancel_route(void);

// Hotspot OTA Update
bool nav_trigger_hotspot_ota_update(const char* query);

// Corner Advisory Controls
void nav_toggle_corner_advisory(void);
void nav_set_corner_advisory_enabled(bool enabled);
const corner_advisory_t* nav_get_corner_advisory(void);

// 3D Map Camera & Speed Auto-Zoom Options
void nav_toggle_perspective_3d_map(void);
void nav_set_perspective_3d_map_enabled(bool enabled);
bool nav_is_perspective_3d_map_enabled(void);

void nav_toggle_speed_auto_zoom(void);
void nav_set_speed_auto_zoom_enabled(bool enabled);
bool nav_is_speed_auto_zoom_enabled(void);

// Renderers
void nav_render_top_map(float x, float y, float w, float h, float scale);
void nav_render_turn_banner(float x, float y, float w, float h);

const char* nav_get_maneuver_text(nav_maneuver_t m);
extern navigation_state_t g_nav;

#ifdef __cplusplus
}
#endif

#endif // NAVIGATION_H
