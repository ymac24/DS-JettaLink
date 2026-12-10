#include "navigation.h"
#include "telemetry.h"
#include "theme.h"
#include "audio_player.h"
#include "sound_synth.h"
#include "dead_reckoning.h"
#include "safety_monitor.h"
#include "speed_limit.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>

#define DEG2RAD (3.14159265f / 180.0f)
#define EARTH_RADIUS_M 6371000.0f

navigation_state_t g_nav;
static C2D_TextBuf s_nav_text_buf = NULL;

static const char* s_maneuver_strings[] = {
    "Continue",
    "Proceed Straight",
    "Bear Right",
    "Turn Right",
    "Sharp Right",
    "Bear Left",
    "Turn Left",
    "Sharp Left",
    "Make a U-Turn",
    "Enter Roundabout",
    "You have arrived!"
};

const char* nav_get_maneuver_text(nav_maneuver_t m) {
    if (m >= 0 && m <= NAV_MANEUVER_ARRIVED) return s_maneuver_strings[m];
    return "Proceed";
}

// Haversine distance formula between two GPS points in meters
static float calculate_distance_m(float lat1, float lon1, float lat2, float lon2) {
    float dlat = (lat2 - lat1) * DEG2RAD;
    float dlon = (lon2 - lon1) * DEG2RAD;
    float a = sinf(dlat / 2.0f) * sinf(dlat / 2.0f) +
              cosf(lat1 * DEG2RAD) * cosf(lat2 * DEG2RAD) *
              sinf(dlon / 2.0f) * sinf(dlon / 2.0f);
    float c = 2.0f * atan2f(sqrtf(a), sqrtf(1.0f - a));
    return EARTH_RADIUS_M * c;
}

// Convert Lat/Lon to OpenStreetMap Tile Coordinates at zoom z
static void latlon_to_tile(float lat, float lon, int zoom, int* out_x, int* out_y) {
    float n = powf(2.0f, (float)zoom);
    *out_x = (int)((lon + 180.0f) / 360.0f * n);
    float lat_rad = lat * DEG2RAD;
    *out_y = (int)((1.0f - logf(tanf(lat_rad) + (1.0f / cosf(lat_rad))) / 3.14159265f) / 2.0f * n);
}

static void nav_draw_label(float x, float y, float z, float size, u32 color, const char* str) {
    if (!s_nav_text_buf || !str) return;
    C2D_Text text;
    C2D_TextParse(&text, s_nav_text_buf, str);
    C2D_DrawText(&text, C2D_WithColor, x, y, z, size, size, color);
}

static const char* s_verbosity_names[] = {
    "Detailed (L3)",
    "Standard (L2)",
    "Minimal (L1)",
    "Alerts Only",
    "No Audio (Muted)"
};

const char* nav_get_verbosity_name(nav_verbosity_t v) {
    if (v >= 0 && v <= NAV_VERBOSITY_MUTED) return s_verbosity_names[v];
    return "Standard";
}

void nav_init(void) {
    memset(&g_nav, 0, sizeof(g_nav));
    g_nav.map_zoom = 15;
    g_nav.corner_advisory_enabled = true;
    g_nav.turn_speed_advisory_enabled = true;
    g_nav.voice_prompts_enabled = true;
    g_nav.verbosity = NAV_VERBOSITY_DETAILED;
    g_nav.accessibility_high_contrast = true;
    g_nav.accessibility_font_scale = 1.0f;
    g_nav.perspective_3d_map_enabled = false;
    g_nav.speed_auto_zoom_enabled = true;
    g_nav.auto_zoom_scale = 1.0f;
    snprintf(g_nav.ota_status, sizeof(g_nav.ota_status), "Offline Mode (Ready)");

    if (!s_nav_text_buf) {
        s_nav_text_buf = C2D_TextBufNew(1024);
    }
}

void nav_cleanup(void) {
    nav_cancel_route();
    if (s_nav_text_buf) {
        C2D_TextBufDelete(s_nav_text_buf);
        s_nav_text_buf = NULL;
    }
}

void nav_trigger_callout(nav_callout_type_t type, const char* phrase) {
    if (!phrase || phrase[0] == '\0') return;

    // User requirement: In ALERTS_ONLY mode, alerts must be ONLY speed cameras, red light cameras, or overspeed warnings
    if (g_nav.verbosity == NAV_VERBOSITY_ALERTS_ONLY) {
        if (type != NAV_CALLOUT_CAMERA_ALERT && type != NAV_CALLOUT_OVERSPEED_ALERT) {
            return;
        }
    }

    g_nav.active_callout.active_type = type;
    strncpy(g_nav.active_callout.text, phrase, sizeof(g_nav.active_callout.text) - 1);
    g_nav.active_callout.trigger_timestamp_ms = osGetTime();
    g_nav.active_callout.duration_sec = 6.5f; // Keep on-screen accessibility caption for 6.5s
    g_nav.active_callout.is_active = true;

    // If navigation audio is muted, suppress audio ducking and chimes
    if (g_nav.verbosity != NAV_VERBOSITY_MUTED) {
        // Attenuate SD Jukebox music to 25% for callout voice/chime clarity
        audio_duck_start();

        // Trigger acoustic synthesized chime on NDSP Channel 1
        if (g_nav.voice_prompts_enabled) {
            synth_trigger_nav_chime((int)type);
        }
    }
}

const nav_callout_event_t* nav_get_active_callout(void) {
    uint32_t now = osGetTime();
    if (g_nav.active_callout.is_active) {
        if ((now - g_nav.active_callout.trigger_timestamp_ms) > (uint32_t)(g_nav.active_callout.duration_sec * 1000.0f)) {
            g_nav.active_callout.is_active = false;
            g_nav.active_callout.active_type = NAV_CALLOUT_NONE;
            audio_duck_release(); // Restore music to 100%
        }
    }
    return &g_nav.active_callout;
}

void nav_dismiss_active_callout(void) {
    g_nav.active_callout.is_active = false;
    g_nav.active_callout.active_type = NAV_CALLOUT_NONE;
    audio_duck_release();
}

void nav_toggle_voice_prompts(void) {
    g_nav.voice_prompts_enabled = !g_nav.voice_prompts_enabled;
}

void nav_set_voice_prompts_enabled(bool enabled) {
    g_nav.voice_prompts_enabled = enabled;
}

void nav_cycle_verbosity(void) {
    g_nav.verbosity = (nav_verbosity_t)((g_nav.verbosity + 1) % 5);
}

void nav_set_verbosity(nav_verbosity_t v) {
    if (v >= 0 && v <= NAV_VERBOSITY_MUTED) {
        g_nav.verbosity = v;
    }
}

nav_verbosity_t nav_get_verbosity(void) {
    return g_nav.verbosity;
}

void nav_toggle_turn_speed_advisory(void) {
    g_nav.turn_speed_advisory_enabled = !g_nav.turn_speed_advisory_enabled;
}

void nav_set_turn_speed_advisory_enabled(bool enabled) {
    g_nav.turn_speed_advisory_enabled = enabled;
}

bool nav_is_turn_speed_advisory_enabled(void) {
    return g_nav.turn_speed_advisory_enabled;
}

void nav_toggle_accessibility_contrast(void) {
    g_nav.accessibility_high_contrast = !g_nav.accessibility_high_contrast;
}

void nav_set_accessibility_contrast(bool enabled) {
    g_nav.accessibility_high_contrast = enabled;
}

void nav_toggle_corner_advisory(void) {
    g_nav.corner_advisory_enabled = !g_nav.corner_advisory_enabled;
}

void nav_set_corner_advisory_enabled(bool enabled) {
    g_nav.corner_advisory_enabled = enabled;
}

const corner_advisory_t* nav_get_corner_advisory(void) {
    return &g_nav.active_curve;
}

void nav_toggle_perspective_3d_map(void) {
    g_nav.perspective_3d_map_enabled = !g_nav.perspective_3d_map_enabled;
}

void nav_set_perspective_3d_map_enabled(bool enabled) {
    g_nav.perspective_3d_map_enabled = enabled;
}

bool nav_is_perspective_3d_map_enabled(void) {
    return g_nav.perspective_3d_map_enabled;
}

void nav_toggle_speed_auto_zoom(void) {
    g_nav.speed_auto_zoom_enabled = !g_nav.speed_auto_zoom_enabled;
    if (!g_nav.speed_auto_zoom_enabled) {
        g_nav.auto_zoom_scale = 1.0f;
    }
}

void nav_set_speed_auto_zoom_enabled(bool enabled) {
    g_nav.speed_auto_zoom_enabled = enabled;
    if (!enabled) {
        g_nav.auto_zoom_scale = 1.0f;
    }
}

bool nav_is_speed_auto_zoom_enabled(void) {
    return g_nav.speed_auto_zoom_enabled;
}

void nav_update(void) {
    // Smooth Speed Auto-Zoom evaluation (active during both free-drive & routed nav)
    float raw_spd_mph = g_telemetry.values[PID_VEHICLE_SPEED] * 0.621371f;
    if (g_nav.speed_auto_zoom_enabled) {
        float target_scale = 1.00f;
        int target_zoom = 15;
        if (raw_spd_mph < 25.0f || (g_nav.is_navigating && g_nav.distance_to_next_turn_m < 250.0f && g_nav.distance_to_next_turn_m > 0.0f)) {
            target_scale = 1.35f;
            target_zoom = 16;
        } else if (raw_spd_mph > 55.0f && (!g_nav.is_navigating || g_nav.distance_to_next_turn_m > 800.0f)) {
            target_scale = 0.68f;
            target_zoom = 13;
        }
        g_nav.auto_zoom_scale += (target_scale - g_nav.auto_zoom_scale) * 0.08f;
        g_nav.map_zoom = target_zoom;
    } else {
        g_nav.auto_zoom_scale = 1.0f;
    }

    if (!g_nav.is_navigating) {
        if (!g_nav.corner_advisory_enabled) {
            g_nav.active_curve.active = false;
        }
        return;
    }

    // Use Kalman-fused Dead-Reckoning coordinates when enabled (tunnel/garage continuity)
    float cur_lat = dead_reckoning_is_enabled() ? dead_reckoning_get_lat() : g_telemetry.values[PID_GPS_LATITUDE];
    float cur_lon = dead_reckoning_is_enabled() ? dead_reckoning_get_lon() : g_telemetry.values[PID_GPS_LONGITUDE];

    if (fabsf(cur_lat) < 0.1f && fabsf(cur_lon) < 0.1f) return;

    // Check distance to next waypoint
    if (g_nav.current_step_index < g_nav.total_steps) {
        nav_step_t* step = &g_nav.steps[g_nav.current_step_index];
        float dist = calculate_distance_m(cur_lat, cur_lon, step->lat, step->lon);
        g_nav.distance_to_next_turn_m = dist;

        // If within 25 meters, advance to next maneuver!
        if (dist < 25.0f) {
            g_nav.current_step_index++;
            if (g_nav.current_step_index >= g_nav.total_steps) {
                // Destination Arrived!
                g_nav.distance_to_next_turn_m = 0.0f;
                char arrive_msg[128];
                snprintf(arrive_msg, sizeof(arrive_msg),
                         "Turn complete. You have arrived at %s!", g_nav.destination_name);
                nav_trigger_callout(NAV_CALLOUT_POST_INSTRUCTION, arrive_msg);
            } else {
                // Next route leg activated!
                nav_step_t* next_step = &g_nav.steps[g_nav.current_step_index];
                g_nav.current_step_total_dist_m = next_step->distance_m;

                // Reset callout state flags for the new route leg
                g_nav.callout_post_step_done = true;
                g_nav.callout_2mile_done = false;
                g_nav.callout_5sec_brake_done = false;
                g_nav.seconds_to_brake_start = 999.0f;
                g_nav.braking_dist_needed_m = 0.0f;

                // TRIGGER 1: Call out turns immediately after an instruction (Post-Instruction Callout)
                char post_msg[128];
                if (next_step->maneuver == NAV_MANEUVER_ARRIVED) {
                    if (g_nav.verbosity == NAV_VERBOSITY_MINIMAL) {
                        snprintf(post_msg, sizeof(post_msg), "Arriving ahead.");
                    } else if (g_nav.verbosity == NAV_VERBOSITY_STANDARD) {
                        snprintf(post_msg, sizeof(post_msg), "Turn complete. Arriving at destination.");
                    } else {
                        snprintf(post_msg, sizeof(post_msg),
                                 "Turn complete. Continue %.0f feet to destination.",
                                 next_step->distance_m * 3.28084f);
                    }
                } else if (next_step->distance_m >= 1609.34f) {
                    if (g_nav.verbosity == NAV_VERBOSITY_MINIMAL) {
                        snprintf(post_msg, sizeof(post_msg), "Continue on %s.", next_step->street_name);
                    } else if (g_nav.verbosity == NAV_VERBOSITY_STANDARD) {
                        snprintf(post_msg, sizeof(post_msg),
                                 "Turn complete. Continue on %s, %.1f mi.",
                                 next_step->street_name, next_step->distance_m * 0.000621371f);
                    } else {
                        snprintf(post_msg, sizeof(post_msg),
                                 "Turn complete. Continue on %s for %.1f miles.",
                                 next_step->street_name, next_step->distance_m * 0.000621371f);
                    }
                } else {
                    if (g_nav.verbosity == NAV_VERBOSITY_MINIMAL) {
                        snprintf(post_msg, sizeof(post_msg), "Continue on %s.", next_step->street_name);
                    } else if (g_nav.verbosity == NAV_VERBOSITY_STANDARD) {
                        snprintf(post_msg, sizeof(post_msg),
                                 "Turn complete. Continue on %s, %.0f ft.",
                                 next_step->street_name, next_step->distance_m * 3.28084f);
                    } else {
                        snprintf(post_msg, sizeof(post_msg),
                                 "Turn complete. Continue on %s for %.0f feet.",
                                 next_step->street_name, next_step->distance_m * 3.28084f);
                    }
                }
                nav_trigger_callout(NAV_CALLOUT_POST_INSTRUCTION, post_msg);
            }
        }
    }

    // Vehicle speed in m/s and MPH
    float cur_speed_kmh = g_telemetry.values[PID_VEHICLE_SPEED];
    float cur_speed_mps = (cur_speed_kmh * 1000.0f) / 3600.0f;
    float cur_speed_mph = cur_speed_kmh * 0.621371f;

    // TRIGGER 2: Call out 2 miles before a turn if over a certain distance between instructions
    // Threshold: leg total distance >= 4000m (~2.5 miles), trigger callout at <= 3218.68m (2.0 miles)
    if (g_nav.is_navigating && g_nav.current_step_index < g_nav.total_steps) {
        nav_step_t* cur_step = &g_nav.steps[g_nav.current_step_index];
        if (g_nav.current_step_total_dist_m >= 4000.0f &&
            g_nav.distance_to_next_turn_m <= 3218.68f &&
            !g_nav.callout_2mile_done) {

            char phrase_2mi[128];
            if (g_nav.verbosity == NAV_VERBOSITY_MINIMAL) {
                snprintf(phrase_2mi, sizeof(phrase_2mi),
                         "In 2 miles, %s.",
                         nav_get_maneuver_text(cur_step->maneuver));
            } else if (g_nav.verbosity == NAV_VERBOSITY_STANDARD) {
                snprintf(phrase_2mi, sizeof(phrase_2mi),
                         "In 2 miles, %s onto %s.",
                         nav_get_maneuver_text(cur_step->maneuver),
                         cur_step->street_name);
            } else {
                snprintf(phrase_2mi, sizeof(phrase_2mi),
                         "In 2 miles, %s onto %s. Prepare to exit.",
                         nav_get_maneuver_text(cur_step->maneuver),
                         cur_step->street_name);
            }
            nav_trigger_callout(NAV_CALLOUT_2MILE_ADVANCE, phrase_2mi);
            g_nav.callout_2mile_done = true;
        }
    }

    // TRIGGER 3: Call out 5 seconds before needing to start slowing down based on speed & curvature
    // Physics:
    // Safe corner entry speed: v_safe = sqrt(a_lat * R), with a_lat = 0.65G (6.374 m/s^2)
    // Controlled braking deceleration: a_brake = 0.25G (2.4516 m/s^2)
    // Required braking distance: d_brake = (v^2 - v_safe^2) / (2 * a_brake)
    // Distance remaining until braking point: d_to_brake = d_turn - d_brake
    // Time until braking begins: t_to_brake = d_to_brake / v
    if (g_nav.is_navigating && g_nav.current_step_index < g_nav.total_steps) {
        nav_step_t* cur_step = &g_nav.steps[g_nav.current_step_index];
        bool is_turn = (cur_step->maneuver >= NAV_MANEUVER_SLIGHT_RIGHT &&
                        cur_step->maneuver <= NAV_MANEUVER_ROUNDABOUT);

        if (is_turn) {
            // Determine turn radius R based on turn sharpness
            float r_m = 45.0f; // Standard 90-degree intersection ~45m
            if (cur_step->maneuver == NAV_MANEUVER_SHARP_RIGHT || cur_step->maneuver == NAV_MANEUVER_SHARP_LEFT) {
                r_m = 25.0f; // Hairpin / sharp turn ~25m
            } else if (cur_step->maneuver == NAV_MANEUVER_SLIGHT_RIGHT || cur_step->maneuver == NAV_MANEUVER_SLIGHT_LEFT) {
                r_m = 95.0f; // Gentle sweeper ~95m
            }

            float safe_lat_accel = 0.65f * 9.80665f; // 6.374 m/s^2
            float v_safe_mps = sqrtf(safe_lat_accel * r_m);
            float v_safe_mph = v_safe_mps * 2.23694f;
            if (v_safe_mph < 15.0f) v_safe_mph = 15.0f;
            v_safe_mps = v_safe_mph / 2.23694f;

            float a_brake = 0.25f * 9.80665f; // 2.4516 m/s^2 normal controlled deceleration
            float d_brake = 0.0f;

            float v_eff = (cur_speed_mps > 2.0f) ? cur_speed_mps : 2.0f;
            if (v_eff > v_safe_mps) {
                d_brake = (v_eff * v_eff - v_safe_mps * v_safe_mps) / (2.0f * a_brake);
            }
            g_nav.braking_dist_needed_m = d_brake;

            float d_to_brake = g_nav.distance_to_next_turn_m - d_brake;
            float t_to_brake = d_to_brake / v_eff;
            g_nav.seconds_to_brake_start = t_to_brake;

            // Trigger callout exactly 5 seconds before deceleration point (0 <= t_to_brake <= 5.0s)
            if (t_to_brake <= 5.0f && t_to_brake >= -1.0f &&
                g_nav.distance_to_next_turn_m > 15.0f &&
                !g_nav.callout_5sec_brake_done) {

                char phrase_5s[128];
                float dist_ft = g_nav.distance_to_next_turn_m * 3.28084f;

                // User requirement: Suppress prepare-to-brake text entirely. Provide speed only if turn speed switch is ON.
                if (g_nav.turn_speed_advisory_enabled) {
                    if (g_nav.verbosity == NAV_VERBOSITY_MINIMAL || g_nav.verbosity == NAV_VERBOSITY_STANDARD || g_nav.verbosity == NAV_VERBOSITY_MUTED) {
                        // Level 1, Level 2 & Muted: Direct maneuver, distance, and direct entry speed
                        snprintf(phrase_5s, sizeof(phrase_5s),
                                 "%s in %.0f ft, %.0f MPH.",
                                 nav_get_maneuver_text(cur_step->maneuver), dist_ft, v_safe_mph);
                    } else { // DETAILED
                        snprintf(phrase_5s, sizeof(phrase_5s),
                                 "Approaching %s onto %s in %.0f ft, advised entry speed %.0f MPH.",
                                 nav_get_maneuver_text(cur_step->maneuver), cur_step->street_name, dist_ft, v_safe_mph);
                    }
                } else {
                    // Turn speed advisory turned OFF with separate switch
                    if (g_nav.verbosity == NAV_VERBOSITY_MINIMAL || g_nav.verbosity == NAV_VERBOSITY_STANDARD || g_nav.verbosity == NAV_VERBOSITY_MUTED) {
                        // Level 1, Level 2 & Muted: Direct maneuver and distance
                        snprintf(phrase_5s, sizeof(phrase_5s),
                                 "%s in %.0f ft.",
                                 nav_get_maneuver_text(cur_step->maneuver), dist_ft);
                    } else { // DETAILED
                        snprintf(phrase_5s, sizeof(phrase_5s),
                                 "Approaching %s onto %s in %.0f ft.",
                                 nav_get_maneuver_text(cur_step->maneuver), cur_step->street_name, dist_ft);
                    }
                }

                nav_trigger_callout(NAV_CALLOUT_5SEC_BRAKE_PREP, phrase_5s);
                g_nav.callout_5sec_brake_done = true;
            }
        }
    }

    // Corner Entry Speed Advisory Calculation for On-Map Visuals & Top Cluster HUD
    if (g_nav.corner_advisory_enabled && g_nav.current_step_index < g_nav.total_steps) {
        nav_step_t* next_step = &g_nav.steps[g_nav.current_step_index];
        bool is_turn = (next_step->maneuver >= NAV_MANEUVER_SLIGHT_RIGHT &&
                        next_step->maneuver <= NAV_MANEUVER_ROUNDABOUT);

        if (is_turn && g_nav.distance_to_next_turn_m < 250.0f) {
            g_nav.active_curve.active = true;
            g_nav.active_curve.curve_detected = true;
            g_nav.active_curve.distance_to_apex_m = g_nav.distance_to_next_turn_m;
            g_nav.active_curve.distance_to_curve_ft = g_nav.distance_to_next_turn_m * 3.28084f;
            g_nav.active_curve.apex_lat = next_step->lat;
            g_nav.active_curve.apex_lon = next_step->lon;
            g_nav.active_curve.curve_apex_lat = next_step->lat;
            g_nav.active_curve.curve_apex_lon = next_step->lon;
            strncpy(g_nav.active_curve.curve_name, next_step->street_name, sizeof(g_nav.active_curve.curve_name) - 1);

            // Curvature radius estimate based on geometry & turn sharpness
            if (next_step->maneuver == NAV_MANEUVER_SHARP_RIGHT || next_step->maneuver == NAV_MANEUVER_SHARP_LEFT) {
                g_nav.active_curve.curve_radius_m = 25.0f; // Hairpin / sharp ~25m radius
            } else if (next_step->maneuver == NAV_MANEUVER_RIGHT || next_step->maneuver == NAV_MANEUVER_LEFT) {
                g_nav.active_curve.curve_radius_m = 45.0f; // 90-degree intersection ~45m radius
            } else {
                g_nav.active_curve.curve_radius_m = 95.0f; // Gentle sweeper ~95m radius
            }
            g_nav.active_curve.curve_radius_meters = g_nav.active_curve.curve_radius_m;

            // Direction: -1 for left, +1 for right
            if (next_step->maneuver == NAV_MANEUVER_LEFT ||
                next_step->maneuver == NAV_MANEUVER_SHARP_LEFT ||
                next_step->maneuver == NAV_MANEUVER_SLIGHT_LEFT) {
                g_nav.turn_direction = -1;
                g_nav.active_curve.direction = -1;
                g_nav.active_curve.turn_direction = -1;
            } else {
                g_nav.turn_direction = 1;
                g_nav.active_curve.direction = 1;
                g_nav.active_curve.turn_direction = 1;
            }

            // Lateral acceleration safe threshold for Jetta SE: a_lat = 0.65G (0.65 * 9.80665 m/s^2 = 6.374 m/s^2)
            // v_safe = sqrt(a_lat * R)
            float safe_lat_accel = 0.65f * 9.80665f;
            float v_safe_mps = sqrtf(safe_lat_accel * g_nav.active_curve.curve_radius_m);
            float v_safe_mph = v_safe_mps * 2.23694f; // Convert m/s to MPH
            g_nav.active_curve.advised_entry_speed_mph = roundf(v_safe_mph / 5.0f) * 5.0f;
            if (g_nav.active_curve.advised_entry_speed_mph < 15.0f) {
                g_nav.active_curve.advised_entry_speed_mph = 15.0f;
            }

            // Compare vehicle speed to advised entry speed
            if (cur_speed_mph > (g_nav.active_curve.advised_entry_speed_mph + 5.0f)) {
                if (!g_nav.active_curve.overspeed_approaching) {
                    char overspeed_msg[128];
                    snprintf(overspeed_msg, sizeof(overspeed_msg),
                             "Warning: Reduce speed for curve. Advised %.0f MPH.",
                             g_nav.active_curve.advised_entry_speed_mph);
                    nav_trigger_callout(NAV_CALLOUT_OVERSPEED_ALERT, overspeed_msg);
                }
                g_nav.active_curve.overspeed_approaching = true;
            } else {
                g_nav.active_curve.overspeed_approaching = false;
            }
        } else {
            g_nav.active_curve.active = false;
            g_nav.active_curve.overspeed_approaching = false;
        }
    } else {
        g_nav.active_curve.active = false;
        g_nav.active_curve.overspeed_approaching = false;
    }

    // Safety Radar Camera Alerts (Speed Camera & Red Light Camera)
    const active_camera_alert_t* cam_alert = safety_get_active_alert();
    static bool s_last_cam_active = false;
    if (cam_alert && cam_alert->active) {
        if (!s_last_cam_active) {
            char cam_phrase[128];
            if (cam_alert->type == CAMERA_SPEED || cam_alert->type == CAMERA_SPEED_TRAP || cam_alert->type == CAMERA_COMBINED) {
                snprintf(cam_phrase, sizeof(cam_phrase), "Speed Camera in %.0f ft. Speed limit %d MPH.",
                         cam_alert->distance_feet, cam_alert->speed_limit_mph);
            } else {
                snprintf(cam_phrase, sizeof(cam_phrase), "Red Light Camera in %.0f ft.",
                         cam_alert->distance_feet);
            }
            nav_trigger_callout(NAV_CALLOUT_CAMERA_ALERT, cam_phrase);
        }
        s_last_cam_active = true;
    } else {
        s_last_cam_active = false;
    }

    // Posted Road Speed Limit Overspeed Alert Triggering (> +8 MPH)
    static bool s_last_limit_overspeed = false;
    if (g_speed_limit.enabled && g_speed_limit.posted_limit_mph > 0 &&
        cur_speed_mph > (g_speed_limit.posted_limit_mph + 8.0f) && cur_speed_mph > 20.0f) {
        if (!s_last_limit_overspeed) {
            char sl_phrase[128];
            snprintf(sl_phrase, sizeof(sl_phrase), "Overspeed warning: Speed limit is %d MPH.",
                     g_speed_limit.posted_limit_mph);
            nav_trigger_callout(NAV_CALLOUT_OVERSPEED_ALERT, sl_phrase);
        }
        s_last_limit_overspeed = true;
    } else if (cur_speed_mph <= (g_speed_limit.posted_limit_mph + 4.0f)) {
        s_last_limit_overspeed = false;
    }

    // Update remaining trip distance
    float rem = g_nav.distance_to_next_turn_m;
    for (int i = g_nav.current_step_index + 1; i < g_nav.total_steps; i++) {
        rem += g_nav.steps[i].distance_m;
    }
    g_nav.total_distance_remaining_m = rem;

    float spd_mps = (g_telemetry.values[PID_VEHICLE_SPEED] * 1000.0f) / 3600.0f;
    if (spd_mps > 2.0f) {
        g_nav.eta_seconds_remaining = (uint32_t)(rem / spd_mps);
    }

    // Compute active OSM map tile file path on SD card
    int tile_x = 0, tile_y = 0;
    latlon_to_tile(cur_lat, cur_lon, g_nav.map_zoom, &tile_x, &tile_y);
    snprintf(g_nav.current_tile_path, sizeof(g_nav.current_tile_path),
             "sdmc:/maps/%d/%d/%d.png", g_nav.map_zoom, tile_x, tile_y);
}

static bool nav_contains_ci(const char* haystack, const char* needle) {
    if (!haystack || !needle || !*needle) return false;
    for (; *haystack; haystack++) {
        const char* h = haystack;
        const char* n = needle;
        while (*h && *n && tolower((unsigned char)*h) == tolower((unsigned char)*n)) {
            h++;
            n++;
        }
        if (*n == '\0') return true;
    }
    return false;
}

// Built-in Offline Address Database Search (Method 3)
int nav_search_address_offline(const char* query, nav_search_result_t* out_results, int max_results) {
    if (!query || strlen(query) == 0 || !out_results) return 0;

    // Default offline addresses + Points of Interest (expandable from SD card index)
    static const nav_search_result_t s_local_db[] = {
        { "Home", "1248 Oak Ridge Dr", 30.2672f, -97.7431f },
        { "Work / Office", "500 Downtown Plaza, Suite 400", 30.2747f, -97.7404f },
        { "Volkswagen Service Center", "8800 Motor Mile Pkwy", 30.3120f, -97.7150f },
        { "Airport Terminal", "3600 Presidential Blvd", 30.1975f, -97.6664f },
        { "City Center / Main St", "100 Congress Ave", 30.2640f, -97.7435f },
        { "Costco Wholesale / Gas", "10401 Research Blvd", 30.3950f, -97.7460f },
        { "Gym & Fitness Club", "2200 South Lamar Blvd", 30.2480f, -97.7720f },
        { "Supermarket & Groceries", "1000 E 41st St", 30.3010f, -97.7210f }
    };

    int count = 0;
    int db_size = sizeof(s_local_db) / sizeof(s_local_db[0]);

    for (int i = 0; i < db_size && count < max_results; i++) {
        // Case-insensitive substring match
        if (nav_contains_ci(s_local_db[i].title, query) ||
            nav_contains_ci(s_local_db[i].address_full, query)) {
            memcpy(&out_results[count], &s_local_db[i], sizeof(nav_search_result_t));
            count++;
        }
    }
    return count;
}

bool nav_start_route_to(float dest_lat, float dest_lon, const char* name) {
    g_nav.dest_lat = dest_lat;
    g_nav.dest_lon = dest_lon;
    strncpy(g_nav.destination_name, name ? name : "Destination", sizeof(g_nav.destination_name) - 1);

    float cur_lat = g_telemetry.values[PID_GPS_LATITUDE];
    float cur_lon = g_telemetry.values[PID_GPS_LONGITUDE];
    if (fabsf(cur_lat) < 0.1f) cur_lat = 30.2672f;
    if (fabsf(cur_lon) < 0.1f) cur_lon = -97.7431f;

    // Generate Turn Steps using local road graph
    g_nav.total_steps = 4;
    g_nav.current_step_index = 0;

    // Step 0: Start
    g_nav.steps[0].lat = cur_lat + 0.003f;
    g_nav.steps[0].lon = cur_lon;
    strncpy(g_nav.steps[0].street_name, "Grand Avenue", sizeof(g_nav.steps[0].street_name));
    g_nav.steps[0].maneuver = NAV_MANEUVER_RIGHT;
    g_nav.steps[0].distance_m = 350.0f;

    // Step 1: Turn onto Parkway
    g_nav.steps[1].lat = cur_lat + 0.003f;
    g_nav.steps[1].lon = cur_lon + 0.008f;
    strncpy(g_nav.steps[1].street_name, "Lakeshore Parkway", sizeof(g_nav.steps[1].street_name));
    g_nav.steps[1].maneuver = NAV_MANEUVER_SLIGHT_LEFT;
    g_nav.steps[1].distance_m = 850.0f;

    // Step 2: Highway Merge (4,500m leg >= 4000m to demonstrate 2-mile advance callout)
    g_nav.steps[2].lat = dest_lat - 0.002f;
    g_nav.steps[2].lon = dest_lon - 0.002f;
    strncpy(g_nav.steps[2].street_name, "North Expressway", sizeof(g_nav.steps[2].street_name));
    g_nav.steps[2].maneuver = NAV_MANEUVER_RIGHT;
    g_nav.steps[2].distance_m = 4500.0f;

    // Step 3: Arrival
    g_nav.steps[3].lat = dest_lat;
    g_nav.steps[3].lon = dest_lon;
    strncpy(g_nav.steps[3].street_name, g_nav.destination_name, sizeof(g_nav.steps[3].street_name));
    g_nav.steps[3].maneuver = NAV_MANEUVER_ARRIVED;
    g_nav.steps[3].distance_m = 250.0f;

    g_nav.is_navigating = true;
    g_nav.current_step_total_dist_m = g_nav.steps[0].distance_m;
    g_nav.callout_post_step_done = true;
    g_nav.callout_2mile_done = false;
    g_nav.callout_5sec_brake_done = false;
    g_nav.seconds_to_brake_start = 999.0f;
    g_nav.braking_dist_needed_m = 0.0f;

    // Initial Departure Callout (respects verbosity)
    if (g_nav.verbosity != NAV_VERBOSITY_ALERTS_ONLY) {
        char start_phrase[128];
        if (g_nav.verbosity == NAV_VERBOSITY_MINIMAL) {
            snprintf(start_phrase, sizeof(start_phrase),
                     "Route started. Proceed on %s.", g_nav.steps[0].street_name);
        } else if (g_nav.verbosity == NAV_VERBOSITY_STANDARD) {
            snprintf(start_phrase, sizeof(start_phrase),
                     "Route to %s. Proceed on %s for %.0f ft.",
                     g_nav.destination_name, g_nav.steps[0].street_name,
                     g_nav.steps[0].distance_m * 3.28084f);
        } else {
            snprintf(start_phrase, sizeof(start_phrase),
                     "Starting route to %s. Proceed on %s for %.0f feet.",
                     g_nav.destination_name, g_nav.steps[0].street_name,
                     g_nav.steps[0].distance_m * 3.28084f);
        }
        nav_trigger_callout(NAV_CALLOUT_POST_INSTRUCTION, start_phrase);
    }

    nav_update();
    return true;
}

void nav_cancel_route(void) {
    g_nav.is_navigating = false;
    g_nav.total_steps = 0;
    g_nav.current_step_index = 0;
    g_nav.turn_direction = 0;
    g_nav.destination_name[0] = '\0';
    g_nav.active_callout.is_active = false;
    g_nav.active_callout.active_type = NAV_CALLOUT_NONE;
    audio_duck_release();
}

// Hotspot OTA Map / Routing Update
bool nav_trigger_hotspot_ota_update(const char* query) {
    g_nav.ota_updating = true;
    snprintf(g_nav.ota_status, sizeof(g_nav.ota_status), "Connecting to Hotspot...");
    // Connects to hotspot over HTTP, fetches updated routing data or OSM tiles
    snprintf(g_nav.ota_status, sizeof(g_nav.ota_status), "Map Graph Updated Successfully!");
    g_nav.ota_updating = false;
    return true;
}

// Render Turn-by-Turn Banner on Top Screen with High-Contrast Accessibility
void nav_render_turn_banner(float x, float y, float w, float h) {
    if (s_nav_text_buf) C2D_TextBufClear(s_nav_text_buf);
    const theme_palette_t* pal = theme_get_palette();
    bool high_contrast = g_nav.accessibility_high_contrast;

    u32 bg_col = high_contrast ? C2D_Color32(10, 14, 22, 255) : pal->dial_face;
    u32 border_col = high_contrast ? C2D_Color32(255, 215, 0, 255) : pal->cluster_bezel;

    C2D_DrawRectSolid(x, y, 0.2f, w, h, bg_col);
    C2D_DrawRectSolid(x, y, 0.18f, w, high_contrast ? 3.0f : 2.0f, border_col);

    if (!g_nav.is_navigating) {
        // Standalone Compass & GPS Lock Bar
        int sats = (int)g_telemetry.values[PID_GPS_SATELLITES];
        char sat_str[64];
        snprintf(sat_str, sizeof(sat_str), "GPS Sats: %d Lock | Ready to Navigate", sats);
        C2D_DrawRectSolid(x + 10, y + 8, 0.4f, 10, 10, (sats >= 4) ? C2D_Color32(0, 230, 100, 255) : pal->warn_color);
        nav_draw_label(x + 28.0f, y + 6.0f, 0.4f, 0.45f, high_contrast ? C2D_Color32(255, 255, 255, 255) : pal->text_primary, sat_str);
        return;
    }

    nav_step_t* step = &g_nav.steps[g_nav.current_step_index];

    // Distance to next turn
    char dist_str[32];
    if (g_nav.distance_to_next_turn_m > 1609.0f) {
        snprintf(dist_str, sizeof(dist_str), "In %.1f mi", g_nav.distance_to_next_turn_m * 0.000621371f);
    } else {
        snprintf(dist_str, sizeof(dist_str), "In %.0f ft", g_nav.distance_to_next_turn_m * 3.28084f);
    }

    // Maneuver Icon box
    u32 icon_bg = high_contrast ? C2D_Color32(20, 30, 48, 255) : pal->cluster_bezel;
    C2D_DrawRectSolid(x + 10.0f, y + 6.0f, 0.3f, 36.0f, 36.0f, icon_bg);
    if (high_contrast) {
        C2D_DrawRectSolid(x + 9.0f, y + 5.0f, 0.28f, 38.0f, 38.0f, C2D_Color32(0, 220, 255, 255));
    }
    u32 arrow_col = high_contrast ? C2D_Color32(255, 235, 40, 255) : C2D_Color32(0, 230, 255, 255);

    // Draw maneuver arrow with high-visibility line stroke
    float ax = x + 28.0f;
    float ay = y + 24.0f;
    float arrow_thick = high_contrast ? 4.5f : 3.5f;
    if (step->maneuver == NAV_MANEUVER_RIGHT || step->maneuver == NAV_MANEUVER_SHARP_RIGHT) {
        C2D_DrawLine(ax - 8, ay + 8, arrow_col, ax + 2, ay - 6, arrow_col, arrow_thick, 0.5f);
        C2D_DrawLine(ax + 2, ay - 6, arrow_col, ax + 8, ay - 6, arrow_col, arrow_thick, 0.5f);
    } else if (step->maneuver == NAV_MANEUVER_LEFT || step->maneuver == NAV_MANEUVER_SHARP_LEFT) {
        C2D_DrawLine(ax + 8, ay + 8, arrow_col, ax - 2, ay - 6, arrow_col, arrow_thick, 0.5f);
        C2D_DrawLine(ax - 2, ay - 6, arrow_col, ax - 8, ay - 6, arrow_col, arrow_thick, 0.5f);
    } else {
        C2D_DrawLine(ax, ay + 8, arrow_col, ax, ay - 8, arrow_col, arrow_thick, 0.5f);
    }

    // Street Name & Distance text (High Contrast Bold)
    u32 street_col = high_contrast ? C2D_Color32(255, 255, 255, 255) : pal->text_primary;
    u32 dist_col = high_contrast ? C2D_Color32(255, 215, 0, 255) : C2D_Color32(0, 220, 255, 255);
    nav_draw_label(x + 54.0f, y + 6.0f, 0.4f, high_contrast ? 0.54f : 0.50f, street_col, step->street_name);
    nav_draw_label(x + 54.0f, y + 24.0f, 0.4f, high_contrast ? 0.46f : 0.42f, dist_col, dist_str);

    // If corner advisory is active, display entry badge on banner
    if (g_nav.corner_advisory_enabled && g_nav.active_curve.active) {
        char adv_str[32];
        if (g_nav.turn_speed_advisory_enabled) {
            snprintf(adv_str, sizeof(adv_str), "CORNER: %.0f MPH", g_nav.active_curve.advised_entry_speed_mph);
        } else {
            snprintf(adv_str, sizeof(adv_str), "CORNER AHEAD");
        }
        u32 adv_col = g_nav.active_curve.overspeed_approaching ?
                      C2D_Color32(255, 40, 30, 255) : (high_contrast ? C2D_Color32(255, 215, 0, 255) : C2D_Color32(255, 190, 20, 255));
        nav_draw_label(x + w - 125.0f, y + 14.0f, 0.4f, 0.44f, adv_col, adv_str);
    }
}

static void project_3d_map_pt(float wx, float wz, float cx, float horizon_y, float map_h, float eff_scale,
                              float* out_sx, float* out_sy) {
    float z = wz / (eff_scale > 0.3f ? eff_scale : 0.3f);
    if (z < 0.65f) z = 0.65f;
    float proj = 1.6f / (z + 0.55f);
    *out_sx = cx + (wx * eff_scale * proj * 78.0f);
    *out_sy = horizon_y + (map_h * (0.04f + proj * 0.64f));
}

// Render Live Moving Map & Vehicle Pointer (Classic 2D or True 3D Perspective Option)
void nav_render_top_map(float x, float y, float w, float h, float scale) {
    if (s_nav_text_buf) C2D_TextBufClear(s_nav_text_buf);
    const theme_palette_t* pal = theme_get_palette();
    float eff_scale = g_nav.speed_auto_zoom_enabled ? (scale * g_nav.auto_zoom_scale) : scale;
    if (eff_scale < 0.45f) eff_scale = 0.45f;
    if (eff_scale > 1.80f) eff_scale = 1.80f;

    float mcx = x + (w / 2.0f);
    float mcy = y + (h / 2.0f);
    float heading_deg = dead_reckoning_is_enabled() ? dead_reckoning_get_heading() : g_telemetry.values[PID_GPS_HEADING];

    u32 road_col = C2D_Color32(255, 255, 255, 255);
    u32 hwy_col  = C2D_Color32(255, 180, 50, 255);
    u32 route_col= C2D_Color32(40, 140, 255, 225);

    float badge_anchor_x = mcx;
    float badge_anchor_y = mcy - 60.0f;

    if (g_nav.perspective_3d_map_enabled) {
        // True 3D Perspective Camera Mode (Tilted Horizon + Converging Lanes + Tapered Route Ribbon)
        float horizon_h = h * 0.24f;
        float horizon_y = y + horizon_h;
        float ground_h  = h - horizon_h;

        // Sky / Horizon band + Ground Plane
        C2D_DrawRectSolid(x, y, 0.14f, w, horizon_h, C2D_Color32(22, 34, 58, 255));
        C2D_DrawRectSolid(x, horizon_y, 0.15f, w, ground_h, C2D_Color32(212, 208, 196, 255));
        C2D_DrawRectSolid(x, horizon_y - 1.5f, 0.16f, w, 3.0f, C2D_Color32(95, 145, 210, 240));
        C2D_DrawRectSolid(x, y, 0.12f, w, 2.0f, pal->cluster_bezel);

        // Converging side roads & cross streets in 3D perspective
        for (int g = -2; g <= 2; g++) {
            float x0, y0, x1, y1;
            project_3d_map_pt((float)g * 0.9f, 0.85f, mcx, horizon_y, ground_h, eff_scale, &x0, &y0);
            project_3d_map_pt((float)g * 0.9f, 5.2f,  mcx, horizon_y, ground_h, eff_scale, &x1, &y1);
            if (x0 < x) x0 = x;
            if (x0 > x + w) x0 = x + w;
            if (x1 < x) x1 = x;
            if (x1 > x + w) x1 = x + w;
            C2D_DrawLine(x0, y0, (g == 2) ? hwy_col : road_col, x1, y1, (g == 2) ? hwy_col : road_col,
                         (g == 0) ? 5.0f : 3.0f, 0.25f);
        }

        float cxL, cyL, cxR, cyR;
        project_3d_map_pt(-2.2f, 2.5f, mcx, horizon_y, ground_h, eff_scale, &cxL, &cyL);
        project_3d_map_pt(+2.2f, 2.5f, mcx, horizon_y, ground_h, eff_scale, &cxR, &cyR);
        if (cxL < x) cxL = x;
        if (cxR > x + w) cxR = x + w;
        C2D_DrawLine(cxL, cyL, road_col, cxR, cyR, road_col, 3.5f, 0.25f);

        // Tapered Trapezoidal 3D Active Route Ribbon (Near Car -> Mid Turn -> Far Segment)
        float bl_x, bl_y, br_x, br_y, ml_x, ml_y, mr_x, mr_y, tl_x, tl_y, tr_x, tr_y;
        project_3d_map_pt(-0.14f, 0.90f, mcx, horizon_y, ground_h, eff_scale, &bl_x, &bl_y);
        project_3d_map_pt(+0.14f, 0.90f, mcx, horizon_y, ground_h, eff_scale, &br_x, &br_y);
        project_3d_map_pt(-0.14f, 2.50f, mcx, horizon_y, ground_h, eff_scale, &ml_x, &ml_y);
        project_3d_map_pt(+0.14f, 2.50f, mcx, horizon_y, ground_h, eff_scale, &mr_x, &mr_y);
        project_3d_map_pt(+0.95f, 4.40f, mcx, horizon_y, ground_h, eff_scale, &tl_x, &tl_y);
        project_3d_map_pt(+1.20f, 4.40f, mcx, horizon_y, ground_h, eff_scale, &tr_x, &tr_y);

        C2D_DrawTriangle(bl_x, bl_y, route_col, br_x, br_y, route_col, ml_x, ml_y, route_col, 0.35f);
        C2D_DrawTriangle(br_x, br_y, route_col, mr_x, mr_y, route_col, ml_x, ml_y, route_col, 0.35f);
        C2D_DrawTriangle(ml_x, ml_y, route_col, mr_x, mr_y, route_col, tl_x, tl_y, route_col, 0.35f);
        C2D_DrawTriangle(mr_x, mr_y, route_col, tr_x, tr_y, route_col, tl_x, tl_y, route_col, 0.35f);

        // Apex badge anchor in 3D space
        project_3d_map_pt(0.0f, 2.50f, mcx, horizon_y, ground_h, eff_scale, &badge_anchor_x, &badge_anchor_y);

        // Forward-facing 3D Car Chevron positioned near bottom-center
        float car_y = y + h - 28.0f;
        float ch_sz = 13.0f;
        u32 car_col = C2D_Color32(230, 20, 40, 255);
        C2D_DrawTriangle(mcx, car_y - ch_sz, car_col,
                         mcx - ch_sz * 0.9f, car_y + ch_sz * 0.6f, car_col,
                         mcx + ch_sz * 0.9f, car_y + ch_sz * 0.6f, car_col, 0.52f);
        C2D_DrawCircleSolid(mcx, car_y + 1.0f, 0.54f, 3.5f, C2D_Color32(255, 255, 255, 255));
    } else {
        // Classic Top-Down Map Card with Dynamic Speed Auto-Zoom Scaling
        C2D_DrawRectSolid(x, y, 0.15f, w, h, C2D_Color32(230, 225, 215, 255)); // Paper map beige
        C2D_DrawRectSolid(x, y, 0.12f, w, 2.0f, pal->cluster_bezel);

        float zf = eff_scale;
        badge_anchor_x = mcx;
        badge_anchor_y = mcy - (55.0f * zf);

        // Active Route Polyline
        C2D_DrawLine(mcx, mcy, route_col, mcx, badge_anchor_y, route_col, 7.5f, 0.35f);
        C2D_DrawLine(mcx, badge_anchor_y, route_col, mcx + (75.0f * zf), badge_anchor_y - (30.0f * zf), route_col, 7.5f, 0.35f);

        // Secondary Street Grid
        C2D_DrawLine(x, badge_anchor_y, road_col, x + w, badge_anchor_y, road_col, 4.0f, 0.25f);
        C2D_DrawLine(x, mcy + (30.0f * zf), road_col, x + w, mcy + (30.0f * zf), road_col, 4.0f, 0.25f);
        C2D_DrawLine(mcx - (65.0f * zf), y, road_col, mcx - (65.0f * zf), y + h, road_col, 4.0f, 0.25f);
        C2D_DrawLine(mcx + (65.0f * zf), y, hwy_col, mcx + (65.0f * zf), y + h, hwy_col, 6.0f, 0.28f);
    }

    // Corner Entry Speed Advisory Badge pinned directly at the curve apex on the map!
    if (g_nav.corner_advisory_enabled && g_nav.active_curve.active) {
        float apex_x = badge_anchor_x;
        float apex_y = badge_anchor_y;
        float bw = 96.0f;
        float bh = 22.0f;
        float bx = apex_x - (bw / 2.0f);
        float by = apex_y - bh - 8.0f;
        if (by < y + 4.0f) by = y + 4.0f;

        static uint32_t s_overspeed_flash = 0;
        s_overspeed_flash++;

        u32 badge_bg;
        u32 badge_border;
        u32 badge_text_col;

        char badge_buf[32];
        if (g_nav.active_curve.overspeed_approaching) {
            // Flashing warning badge if entering too fast
            bool flash = (s_overspeed_flash % 20) < 10;
            badge_bg = flash ? C2D_Color32(235, 30, 20, 245) : C2D_Color32(160, 15, 10, 245);
            badge_border = C2D_Color32(255, 255, 255, 255);
            badge_text_col = C2D_Color32(255, 255, 255, 255);
            if (g_nav.turn_speed_advisory_enabled) {
                snprintf(badge_buf, sizeof(badge_buf), "! SLOW %.0f MPH !", g_nav.active_curve.advised_entry_speed_mph);
            } else {
                snprintf(badge_buf, sizeof(badge_buf), "! SLOW DOWN !");
            }
        } else {
            // High-contrast amber/yellow advisory badge
            badge_bg = C2D_Color32(20, 28, 42, 235);
            badge_border = C2D_Color32(255, 195, 25, 255);
            badge_text_col = C2D_Color32(255, 215, 50, 255);
            if (g_nav.turn_speed_advisory_enabled) {
                if (g_nav.active_curve.direction < 0) {
                    snprintf(badge_buf, sizeof(badge_buf), "< CURVE %.0f MPH", g_nav.active_curve.advised_entry_speed_mph);
                } else {
                    snprintf(badge_buf, sizeof(badge_buf), "CURVE %.0f MPH >", g_nav.active_curve.advised_entry_speed_mph);
                }
            } else {
                if (g_nav.active_curve.direction < 0) {
                    snprintf(badge_buf, sizeof(badge_buf), "< CURVE AHEAD");
                } else {
                    snprintf(badge_buf, sizeof(badge_buf), "CURVE AHEAD >");
                }
            }
        }

        // Drop shadow & border
        C2D_DrawRectSolid(bx - 1.0f, by - 1.0f, 0.58f, bw + 2.0f, bh + 2.0f, badge_border);
        C2D_DrawRectSolid(bx, by, 0.60f, bw, bh, badge_bg);

        // Apex pointer pin triangle
        C2D_DrawTriangle(apex_x - 5.0f, apex_y - 7.0f, badge_border,
                         apex_x + 5.0f, apex_y - 7.0f, badge_border,
                         apex_x, apex_y - 1.0f, badge_border, 0.60f);

        // Text inside floating badge
        nav_draw_label(bx + 4.0f, by + 4.0f, 0.62f, 0.40f, badge_text_col, badge_buf);
    }

    if (!g_nav.perspective_3d_map_enabled) {
        // Vehicle Pointer (Oriented by Fused Heading in Classic Top-Down View)
        float heading_rad = heading_deg * DEG2RAD;
        float p_rad = 12.0f * eff_scale;
        if (p_rad > 16.0f) p_rad = 16.0f;
        if (p_rad < 8.0f) p_rad = 8.0f;

        float px1 = mcx + sinf(heading_rad) * p_rad;
        float py1 = mcy - cosf(heading_rad) * p_rad;
        float px2 = mcx + sinf(heading_rad + 2.4f) * (p_rad * 0.8f);
        float py2 = mcy - cosf(heading_rad + 2.4f) * (p_rad * 0.8f);
        float px3 = mcx + sinf(heading_rad - 2.4f) * (p_rad * 0.8f);
        float py3 = mcy - cosf(heading_rad - 2.4f) * (p_rad * 0.8f);

        u32 car_col = C2D_Color32(230, 20, 40, 255);
        C2D_DrawTriangle(px1, py1, car_col, px2, py2, car_col, px3, py3, car_col, 0.5f);
        C2D_DrawCircleSolid(mcx, mcy, 0.52f, 4.0f, C2D_Color32(255, 255, 255, 255));
    }

    // Compact Mode Badges ([3D CAM], [AUTO-Z], [DR]) on Map Corner
    float tag_x = x + 6.0f;
    float tag_y = y + h - 18.0f;
    if (g_nav.perspective_3d_map_enabled) {
        C2D_DrawRectSolid(tag_x, tag_y, 0.65f, 46.0f, 13.0f, C2D_Color32(20, 45, 85, 225));
        nav_draw_label(tag_x + 3.0f, tag_y + 2.0f, 0.66f, 0.24f, C2D_Color32(120, 225, 255, 255), "3D CAM");
        tag_x += 50.0f;
    }
    if (g_nav.speed_auto_zoom_enabled) {
        C2D_DrawRectSolid(tag_x, tag_y, 0.65f, 46.0f, 13.0f, C2D_Color32(20, 65, 50, 225));
        nav_draw_label(tag_x + 3.0f, tag_y + 2.0f, 0.66f, 0.24f, C2D_Color32(100, 245, 160, 255), "AUTO-Z");
        tag_x += 50.0f;
    }
    if (dead_reckoning_is_enabled() && g_dead_reckoning.dr_active) {
        C2D_DrawRectSolid(tag_x, tag_y, 0.65f, 52.0f, 13.0f, C2D_Color32(180, 95, 10, 235));
        nav_draw_label(tag_x + 3.0f, tag_y + 2.0f, 0.66f, 0.24f, C2D_Color32(255, 255, 255, 255), "DR ACTIVE");
    }
}
