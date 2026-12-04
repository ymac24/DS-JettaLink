#include "safety_monitor.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define MAX_CAMERAS 256
#define ALERT_DISTANCE_FEET 1500.0f
#define DEG_TO_RAD (3.14159265358979323846f / 180.0f)
#define EARTH_RADIUS_MILES 3958.8f

safety_monitor_state_t g_safety;

// Built-in starter camera POIs (can be expanded via SD card)
static camera_entry_t s_cameras[MAX_CAMERAS] = {
    {30.2672f, -97.7431f, CAMERA_SPEED, 45, "Downtown Expressway"},
    {30.2849f, -97.7341f, CAMERA_RED_LIGHT, 35, "University Ave & 24th"},
    {30.3072f, -97.7121f, CAMERA_SPEED_TRAP, 55, "Airport Blvd Overpass"},
    {30.3800f, -97.7300f, CAMERA_COMBINED, 40, "Domain North Entrance"},
    {30.2200f, -97.7500f, CAMERA_SPEED, 50, "South Congress Pkwy"},
    {40.7128f, -74.0060f, CAMERA_SPEED, 25, "Broadway & 42nd St"},
    {40.7580f, -73.9855f, CAMERA_RED_LIGHT, 25, "Times Square Blvd"},
    {34.0522f, -118.2437f, CAMERA_SPEED_TRAP, 65, "I-10 Harbor Transitway"},
    {41.8781f, -87.6298f, CAMERA_SPEED, 30, "Lakeshore Drive North"}
};
static int s_camera_count = 9;

// Calculate distance in feet using Haversine formula
static float calculate_distance_feet(float lat1, float lon1, float lat2, float lon2) {
    float dlat = (lat2 - lat1) * DEG_TO_RAD;
    float dlon = (lon2 - lon1) * DEG_TO_RAD;
    float a = sinf(dlat / 2.0f) * sinf(dlat / 2.0f) +
              cosf(lat1 * DEG_TO_RAD) * cosf(lat2 * DEG_TO_RAD) *
              sinf(dlon / 2.0f) * sinf(dlon / 2.0f);
    float c = 2.0f * atan2f(sqrtf(a), sqrtf(1.0f - a));
    float miles = EARTH_RADIUS_MILES * c;
    return miles * 5280.0f;
}

// Calculate bearing in degrees from point 1 to point 2
static float calculate_bearing_deg(float lat1, float lon1, float lat2, float lon2) {
    float phi1 = lat1 * DEG_TO_RAD;
    float phi2 = lat2 * DEG_TO_RAD;
    float delta_lambda = (lon2 - lon1) * DEG_TO_RAD;

    float y = sinf(delta_lambda) * cosf(phi2);
    float x = cosf(phi1) * sinf(phi2) - sinf(phi1) * cosf(phi2) * cosf(delta_lambda);
    float theta = atan2f(y, x);
    float bearing = fmodf((theta * 180.0f / 3.14159265f) + 360.0f, 360.0f);
    return bearing;
}

void safety_monitor_init(void) {
    memset(&g_safety, 0, sizeof(safety_monitor_state_t));
    g_safety.camera_alerts_enabled = true;

    // Strict user specification: Tire monitor default is OFF
    g_safety.tire_monitor.enabled = false;
    g_safety.tire_monitor.calibrated = false;
    g_safety.tire_monitor.baseline_fl = 1.0f;
    g_safety.tire_monitor.baseline_fr = 1.0f;
    g_safety.tire_monitor.baseline_rl = 1.0f;
    g_safety.tire_monitor.baseline_rr = 1.0f;

    // Try loading SD card custom cameras
    safety_camera_load_sd("sdmc:/3ds/jetta_telemetry_pro_v3_15/cameras.csv");
}

void safety_monitor_cleanup(void) {
    // No dynamic memory required
}

void safety_camera_toggle(void) {
    g_safety.camera_alerts_enabled = !g_safety.camera_alerts_enabled;
    if (!g_safety.camera_alerts_enabled) {
        g_safety.active_alert.active = false;
    }
}

int safety_camera_load_sd(const char* filepath) {
    FILE* f = fopen(filepath, "r");
    if (!f) return 0;

    char line[128];
    int loaded = 0;
    while (fgets(line, sizeof(line), f) && s_camera_count < MAX_CAMERAS) {
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
        float lat, lon;
        int type, limit;
        char name[32];
        if (sscanf(line, "%f,%f,%d,%d,%31[^\r\n]", &lat, &lon, &type, &limit, name) >= 4) {
            s_cameras[s_camera_count].lat = lat;
            s_cameras[s_camera_count].lon = lon;
            s_cameras[s_camera_count].type = (camera_type_t)type;
            s_cameras[s_camera_count].speed_limit_mph = limit;
            strncpy(s_cameras[s_camera_count].name, name, 31);
            s_cameras[s_camera_count].name[31] = '\0';
            s_camera_count++;
            loaded++;
        }
    }
    fclose(f);
    return loaded;
}

const active_camera_alert_t* safety_get_active_alert(void) {
    return &g_safety.active_alert;
}

void safety_tire_toggle(void) {
    g_safety.tire_monitor.enabled = !g_safety.tire_monitor.enabled;
}

void safety_tire_set_enabled(bool enabled) {
    g_safety.tire_monitor.enabled = enabled;
}

void safety_tire_start_calibration(void) {
    g_safety.tire_monitor.calibrated = false;
    g_safety.tire_monitor.calibration_samples = 0;
    g_safety.tire_monitor.sum_fl = 0.0f;
    g_safety.tire_monitor.sum_fr = 0.0f;
    g_safety.tire_monitor.sum_rl = 0.0f;
    g_safety.tire_monitor.sum_rr = 0.0f;
}

const tire_monitor_t* safety_get_tire_state(void) {
    return &g_safety.tire_monitor;
}

void safety_monitor_update(float lat, float lon, float current_speed_mph, float heading_deg,
                          float ws_fl, float ws_fr, float ws_rl, float ws_rr, float steering_deg) {
    // ----------------------------------------------------
    // 1. Speed & Red Light Camera Radar Detection
    // ----------------------------------------------------
    g_safety.active_alert.active = false;

    if (g_safety.camera_alerts_enabled && (lat != 0.0f || lon != 0.0f)) {
        float closest_dist = ALERT_DISTANCE_FEET;
        float closest_bearing = 0.0f;
        int closest_idx = -1;

        for (int i = 0; i < s_camera_count; i++) {
            // Fast bounding-box pre-filter (~3,640ft) skips Haversine trig for out-of-range cameras
            if (fabsf(lat - s_cameras[i].lat) > 0.01f || fabsf(lon - s_cameras[i].lon) > 0.01f) {
                continue;
            }
            float dist = calculate_distance_feet(lat, lon, s_cameras[i].lat, s_cameras[i].lon);
            if (dist < closest_dist) {
                // Check if camera is roughly in front of the vehicle (+/- 75 degrees of heading)
                float bearing = calculate_bearing_deg(lat, lon, s_cameras[i].lat, s_cameras[i].lon);
                float angle_diff = fabsf(bearing - heading_deg);
                if (angle_diff > 180.0f) angle_diff = 360.0f - angle_diff;

                if (angle_diff <= 75.0f || current_speed_mph < 5.0f) {
                    closest_dist = dist;
                    closest_bearing = bearing;
                    closest_idx = i;
                }
            }
        }

        if (closest_idx >= 0) {
            g_safety.active_alert.active = true;
            g_safety.active_alert.type = s_cameras[closest_idx].type;
            g_safety.active_alert.speed_limit_mph = s_cameras[closest_idx].speed_limit_mph;
            g_safety.active_alert.distance_feet = closest_dist;
            g_safety.active_alert.bearing_deg = closest_bearing;
            g_safety.active_alert.over_speed = (current_speed_mph > s_cameras[closest_idx].speed_limit_mph + 3.0f);
            strncpy(g_safety.active_alert.name, s_cameras[closest_idx].name, 31);
            g_safety.active_alert.name[31] = '\0';
        }
    }

    // ----------------------------------------------------
    // 2. ABS Wheel Speed Tire Imbalance & Tread Wear Analysis
    // ----------------------------------------------------
    if (!g_safety.tire_monitor.enabled) {
        return;
    }

    // Only sample when driving straight (steering angle < 4 deg) and moving steadily (> 20 km/h)
    if (fabsf(steering_deg) < 4.0f && ws_fl > 20.0f && ws_fr > 20.0f && ws_rl > 20.0f && ws_rr > 20.0f) {
        float avg_front = (ws_fl + ws_fr) * 0.5f;
        float avg_rear = (ws_rl + ws_rr) * 0.5f;
        float avg_all = (avg_front + avg_rear) * 0.5f;

        if (avg_all > 10.0f) {
            float ratio_fl = ws_fl / avg_all;
            float ratio_fr = ws_fr / avg_all;
            float ratio_rl = ws_rl / avg_all;
            float ratio_rr = ws_rr / avg_all;

            // Calibration routine (samples 120 valid frames ~2.4 seconds of straight cruising)
            if (!g_safety.tire_monitor.calibrated) {
                g_safety.tire_monitor.sum_fl += ratio_fl;
                g_safety.tire_monitor.sum_fr += ratio_fr;
                g_safety.tire_monitor.sum_rl += ratio_rl;
                g_safety.tire_monitor.sum_rr += ratio_rr;
                g_safety.tire_monitor.calibration_samples++;

                if (g_safety.tire_monitor.calibration_samples >= 120) {
                    float n = (float)g_safety.tire_monitor.calibration_samples;
                    g_safety.tire_monitor.baseline_fl = g_safety.tire_monitor.sum_fl / n;
                    g_safety.tire_monitor.baseline_fr = g_safety.tire_monitor.sum_fr / n;
                    g_safety.tire_monitor.baseline_rl = g_safety.tire_monitor.sum_rl / n;
                    g_safety.tire_monitor.baseline_rr = g_safety.tire_monitor.sum_rr / n;
                    g_safety.tire_monitor.calibrated = true;
                }
            } else {
                // Calculate percentage deviation from baseline
                // An under-inflated or worn tire has a smaller rolling radius, rotating FASTER (+ deviation)
                float dev_fl = ((ratio_fl / g_safety.tire_monitor.baseline_fl) - 1.0f) * 100.0f;
                float dev_fr = ((ratio_fr / g_safety.tire_monitor.baseline_fr) - 1.0f) * 100.0f;
                float dev_rl = ((ratio_rl / g_safety.tire_monitor.baseline_rl) - 1.0f) * 100.0f;
                float dev_rr = ((ratio_rr / g_safety.tire_monitor.baseline_rr) - 1.0f) * 100.0f;

                // Low-pass filter for smooth gauge readings
                g_safety.tire_monitor.dev_fl = g_safety.tire_monitor.dev_fl * 0.95f + dev_fl * 0.05f;
                g_safety.tire_monitor.dev_fr = g_safety.tire_monitor.dev_fr * 0.95f + dev_fr * 0.05f;
                g_safety.tire_monitor.dev_rl = g_safety.tire_monitor.dev_rl * 0.95f + dev_rl * 0.05f;
                g_safety.tire_monitor.dev_rr = g_safety.tire_monitor.dev_rr * 0.95f + dev_rr * 0.05f;

                // Thresholds: > +2.5% indicates moderate pressure loss (~5-7 PSI down)
                // > +4.5% indicates severe puncture or severe tread mismatch
                g_safety.tire_monitor.alert_fl = (fabsf(g_safety.tire_monitor.dev_fl) > 2.5f);
                g_safety.tire_monitor.alert_fr = (fabsf(g_safety.tire_monitor.dev_fr) > 2.5f);
                g_safety.tire_monitor.alert_rl = (fabsf(g_safety.tire_monitor.dev_rl) > 2.5f);
                g_safety.tire_monitor.alert_rr = (fabsf(g_safety.tire_monitor.dev_rr) > 2.5f);

                g_safety.tire_monitor.severe_imbalance = (
                    fabsf(g_safety.tire_monitor.dev_fl) > 4.5f ||
                    fabsf(g_safety.tire_monitor.dev_fr) > 4.5f ||
                    fabsf(g_safety.tire_monitor.dev_rl) > 4.5f ||
                    fabsf(g_safety.tire_monitor.dev_rr) > 4.5f
                );
            }
        }
    }
}
