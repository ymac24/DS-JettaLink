#include "trip_summary.h"
#include "media_bridge.h"
#include "qr_manager.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#define LAST_PARKED_PATH "sdmc:/3ds/jetta_telemetry_v3_2_bluetooth/last_parked.cfg"

trip_summary_state_t g_trip_summary;
static C2D_TextBuf   s_sum_text_buf = NULL;

static void draw_sum_text(float x, float y, float z, float scale, u32 col, const char* str) {
    if (!s_sum_text_buf || !str) return;
    C2D_Text t;
    C2D_TextParse(&t, s_sum_text_buf, str);
    C2D_DrawText(&t, C2D_WithColor, x, y, z, scale, scale, col);
}

const char* trip_summary_get_cat_name(trip_category_t cat) {
    switch (cat) {
        case TRIP_CAT_COMMUTE:  return "Commute";
        case TRIP_CAT_ERRANDS:  return "Errands";
        case TRIP_CAT_ROADTRIP: return "Road Trip";
        case TRIP_CAT_SPIRITED: return "Sport / Fun";
        default:                return "Drive";
    }
}

void trip_summary_init(void) {
    memset(&g_trip_summary, 0, sizeof(g_trip_summary));
    // STRICT DEFAULTS: ALL OPT-IN TRIP FEATURES OFF (User choice persistence via layout.cfg)
    g_trip_summary.trip_summary_enabled        = false;
    g_trip_summary.last_parked_pin_enabled     = false;
    g_trip_summary.startup_trip_prompt_enabled = false;
    g_trip_summary.min_batt_v                  = 14.2f;
    strncpy(g_trip_summary.active_trip_name, "Drive", sizeof(g_trip_summary.active_trip_name) - 1);
    strncpy(g_trip_summary.maps_pin_status, "Maps Pin: Idle", sizeof(g_trip_summary.maps_pin_status) - 1);
    s_sum_text_buf = C2D_TextBufNew(1024);
    trip_summary_load_parked_pin();
}

void trip_summary_cleanup(void) {
    if (s_sum_text_buf) {
        C2D_TextBufDelete(s_sum_text_buf);
        s_sum_text_buf = NULL;
    }
}

void trip_summary_set_enabled(bool enabled) {
    g_trip_summary.trip_summary_enabled = enabled;
    if (!enabled) g_trip_summary.overlay_active = false;
}

void trip_summary_toggle(void) {
    trip_summary_set_enabled(!g_trip_summary.trip_summary_enabled);
}

bool trip_summary_is_enabled(void) {
    return g_trip_summary.trip_summary_enabled;
}

void trip_summary_set_parked_pin_enabled(bool enabled) {
    g_trip_summary.last_parked_pin_enabled = enabled;
}

void trip_summary_toggle_parked_pin(void) {
    trip_summary_set_parked_pin_enabled(!g_trip_summary.last_parked_pin_enabled);
}

bool trip_summary_is_parked_pin_enabled(void) {
    return g_trip_summary.last_parked_pin_enabled;
}

void trip_summary_set_startup_prompt_enabled(bool enabled) {
    g_trip_summary.startup_trip_prompt_enabled = enabled;
    if (!enabled) g_trip_summary.startup_prompt_active = false;
}

void trip_summary_toggle_startup_prompt(void) {
    trip_summary_set_startup_prompt_enabled(!g_trip_summary.startup_trip_prompt_enabled);
}

bool trip_summary_is_startup_prompt_enabled(void) {
    return g_trip_summary.startup_trip_prompt_enabled;
}

void trip_summary_open_trip_selector(void) {
    g_trip_summary.startup_prompt_active = true;
}

void trip_summary_select_trip(trip_category_t cat) {
    if (cat >= TRIP_CAT_COUNT) cat = TRIP_CAT_NONE;
    g_trip_summary.active_trip_cat = (uint8_t)cat;
    strncpy(g_trip_summary.active_trip_name, trip_summary_get_cat_name(cat),
            sizeof(g_trip_summary.active_trip_name) - 1);
    g_trip_summary.startup_prompt_active = false;
    g_trip_summary.trip_start_ms = osGetTime();
}

void trip_summary_dismiss_trip_selector(void) {
    g_trip_summary.startup_prompt_active = false;
}

bool trip_summary_is_startup_prompt_active(void) {
    return g_trip_summary.startup_prompt_active;
}

bool trip_summary_send_maps_pin_to_phone(float cur_lat, float cur_lon, bool gps_fix, bool show_qr) {
    float use_lat = g_trip_summary.has_parked_pin ? g_trip_summary.parked_lat : cur_lat;
    float use_lon = g_trip_summary.has_parked_pin ? g_trip_summary.parked_lon : cur_lon;

    if (gps_fix && (cur_lat != 0.0f || cur_lon != 0.0f) && !g_trip_summary.trip_ended_pin_ready) {
        use_lat = cur_lat;
        use_lon = cur_lon;
    }

    if (use_lat == 0.0f && use_lon == 0.0f) {
        strncpy(g_trip_summary.maps_pin_status, "No GPS Pin Available", sizeof(g_trip_summary.maps_pin_status) - 1);
        return false;
    }

    g_trip_summary.has_parked_pin = true;
    g_trip_summary.parked_lat = use_lat;
    g_trip_summary.parked_lon = use_lon;
    trip_summary_save_parked_pin();

    bool ok = media_bridge_send_maps_pin(use_lat, use_lon, g_trip_summary.active_trip_cat, true);
    char maps_url[96];
    snprintf(maps_url, sizeof(maps_url), "https://maps.google.com/?q=%.6f,%.6f", use_lat, use_lon);

    snprintf(g_trip_summary.maps_pin_status, sizeof(g_trip_summary.maps_pin_status),
             ok ? "Maps Pin Sent -> Phone/QR" : "Maps Pin Saved -> QR Only");
    if (show_qr) {
        qr_manager_generate(maps_url, "GOOGLE MAPS PARKED PIN");
    }
    return true;
}

void trip_summary_dismiss_overlay(void) {
    g_trip_summary.overlay_active = false;
}

bool trip_summary_is_overlay_active(void) {
    return g_trip_summary.overlay_active;
}

bool trip_summary_save_parked_pin(void) {
    FILE* f = fopen(LAST_PARKED_PATH, "w");
    if (!f) return false;
    fprintf(f, "# Jetta 3DS v3.2_Bluetooth Last Parked GPS Pin\n");
    fprintf(f, "lat=%.6f\nlon=%.6f\ntime=%s\ntrip=%s\n",
            g_trip_summary.parked_lat, g_trip_summary.parked_lon,
            g_trip_summary.parked_time_str, g_trip_summary.active_trip_name);
    fclose(f);
    return true;
}

bool trip_summary_load_parked_pin(void) {
    FILE* f = fopen(LAST_PARKED_PATH, "r");
    if (!f) return false;
    char line[96];
    bool got_lat = false, got_lon = false;
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "lat=%f", &g_trip_summary.parked_lat) == 1) got_lat = true;
        else if (sscanf(line, "lon=%f", &g_trip_summary.parked_lon) == 1) got_lon = true;
        else if (sscanf(line, "time=%31[^\r\n]", g_trip_summary.parked_time_str) == 1) {}
        else if (sscanf(line, "trip=%23[^\r\n]", g_trip_summary.active_trip_name) == 1) {}
    }
    fclose(f);
    g_trip_summary.has_parked_pin = (got_lat && got_lon);
    return g_trip_summary.has_parked_pin;
}

void trip_summary_update(float rpm, float speed_mph, float ect_c, float atf_c, float oil_c,
                         float brake_f, float batt_v, float trip_dist_mi, float avg_mpg,
                         float fuel_cost, float lat, float lon, bool gps_fix) {
    u64 now = osGetTime();

    if (g_trip_summary.overlay_active && now >= g_trip_summary.overlay_until_ms) {
        g_trip_summary.overlay_active = false;
    }

    if (!g_trip_summary.trip_summary_enabled &&
        !g_trip_summary.last_parked_pin_enabled &&
        !g_trip_summary.startup_trip_prompt_enabled) {
        return;
    }

    if (rpm >= 500.0f) {
        if (!g_trip_summary.engine_was_running) {
            // New drive cycle started — reset peaks & prompt for trip category if enabled
            g_trip_summary.engine_was_running   = true;
            g_trip_summary.shutdown_handled     = false;
            g_trip_summary.trip_ended_pin_ready = false;
            g_trip_summary.trip_start_ms        = now;
            g_trip_summary.peak_ect_c           = ect_c;
            g_trip_summary.peak_atf_c           = atf_c;
            g_trip_summary.peak_oil_c           = oil_c;
            g_trip_summary.peak_brake_f         = brake_f;
            g_trip_summary.min_batt_v           = batt_v;
            g_trip_summary.overlay_active       = false;
            if (g_trip_summary.startup_trip_prompt_enabled) {
                g_trip_summary.startup_prompt_active = true;
            }
        }
        g_trip_summary.engine_off_since_ms = 0;

        if (ect_c > g_trip_summary.peak_ect_c)   g_trip_summary.peak_ect_c = ect_c;
        if (atf_c > g_trip_summary.peak_atf_c)   g_trip_summary.peak_atf_c = atf_c;
        if (oil_c > g_trip_summary.peak_oil_c)   g_trip_summary.peak_oil_c = oil_c;
        if (brake_f > g_trip_summary.peak_brake_f) g_trip_summary.peak_brake_f = brake_f;
        if (batt_v > 6.0f && batt_v < g_trip_summary.min_batt_v) g_trip_summary.min_batt_v = batt_v;
    } else if (g_trip_summary.engine_was_running && rpm < 50.0f && speed_mph < 1.0f && !g_trip_summary.shutdown_handled) {
        if (g_trip_summary.engine_off_since_ms == 0) {
            g_trip_summary.engine_off_since_ms = now;
        } else if ((now - g_trip_summary.engine_off_since_ms) >= 2500) {
            // Ignition-OFF confirmed!
            g_trip_summary.shutdown_handled      = true;
            g_trip_summary.engine_was_running    = false;
            g_trip_summary.startup_prompt_active = false;
            g_trip_summary.final_duration_sec    = (uint32_t)((now - g_trip_summary.trip_start_ms) / 1000ULL);
            g_trip_summary.final_distance_mi     = trip_dist_mi;
            g_trip_summary.final_avg_mpg         = avg_mpg;
            g_trip_summary.final_fuel_cost       = fuel_cost;

            if (gps_fix || (lat != 0.0f && lon != 0.0f)) {
                g_trip_summary.has_parked_pin       = true;
                g_trip_summary.trip_ended_pin_ready = true;
                g_trip_summary.parked_lat           = lat;
                g_trip_summary.parked_lon           = lon;
                time_t raw;
                time(&raw);
                struct tm* ti = localtime(&raw);
                if (ti) {
                    snprintf(g_trip_summary.parked_time_str, sizeof(g_trip_summary.parked_time_str),
                             "%04d-%02d-%02d %02d:%02d",
                             ti->tm_year + 1900, ti->tm_mon + 1, ti->tm_mday, ti->tm_hour, ti->tm_min);
                } else {
                    strncpy(g_trip_summary.parked_time_str, "Parked", sizeof(g_trip_summary.parked_time_str) - 1);
                }
                trip_summary_save_parked_pin();
                if (g_trip_summary.last_parked_pin_enabled) {
                    media_bridge_send_parked_pin(lat, lon);
                }
            }

            if (g_trip_summary.trip_summary_enabled) {
                g_trip_summary.overlay_active   = true;
                g_trip_summary.overlay_until_ms = now + 15000;
            }
        }
    }
}

void trip_summary_render_top(const theme_palette_t* pal) {
    if (!g_trip_summary.overlay_active) return;
    if (s_sum_text_buf) C2D_TextBufClear(s_sum_text_buf);

    C2D_DrawRectSolid(26.0f, 22.0f, 0.70f, 348.0f, 196.0f, C2D_Color32(12, 18, 30, 245));
    C2D_DrawRectSolid(26.0f, 22.0f, 0.72f, 348.0f, 26.0f, C2D_Color32(0, 125, 185, 255));
    char hdr[64];
    snprintf(hdr, sizeof(hdr), "TRIP SUMMARY: %s", g_trip_summary.active_trip_name);
    draw_sum_text(38.0f, 27.0f, 0.75f, 0.46f, C2D_Color32(255, 255, 255, 255), hdr);

    char l1[64], l2[64], l3[64], l4[64], l5[80];
    uint32_t mins = g_trip_summary.final_duration_sec / 60;
    uint32_t secs = g_trip_summary.final_duration_sec % 60;
    snprintf(l1, sizeof(l1), "Trip: %.2f mi | Duration: %lu:%02lu",
             g_trip_summary.final_distance_mi, (unsigned long)mins, (unsigned long)secs);
    snprintf(l2, sizeof(l2), "Avg MPG: %.1f | Est Cost: $%.2f",
             g_trip_summary.final_avg_mpg, g_trip_summary.final_fuel_cost);
    snprintf(l3, sizeof(l3), "Peak ECT: %.0f C | Peak ATF: %.0f C | Oil: %.0f C",
             g_trip_summary.peak_ect_c, g_trip_summary.peak_atf_c, g_trip_summary.peak_oil_c);
    snprintf(l4, sizeof(l4), "Peak Brake: %.0f F | Min Batt: %.2f V",
             g_trip_summary.peak_brake_f, g_trip_summary.min_batt_v);

    u32 txt_col = pal ? pal->text_primary : C2D_Color32(240, 245, 255, 255);
    draw_sum_text(40.0f, 58.0f,  0.75f, 0.44f, txt_col, l1);
    draw_sum_text(40.0f, 84.0f,  0.75f, 0.44f, C2D_Color32(0, 230, 140, 255), l2);
    draw_sum_text(40.0f, 112.0f, 0.75f, 0.40f, C2D_Color32(255, 200, 70, 255), l3);
    draw_sum_text(40.0f, 138.0f, 0.75f, 0.40f, C2D_Color32(160, 210, 255, 255), l4);

    if (g_trip_summary.has_parked_pin) {
        snprintf(l5, sizeof(l5), "A: SEND GOOGLE MAPS PIN (%.4f,%.4f) | B: CLOSE",
                 g_trip_summary.parked_lat, g_trip_summary.parked_lon);
        draw_sum_text(34.0f, 174.0f, 0.75f, 0.30f, C2D_Color32(0, 235, 190, 255), l5);
    } else {
        draw_sum_text(40.0f, 174.0f, 0.75f, 0.34f, C2D_Color32(170, 180, 200, 255),
                      "Press B to dismiss Trip Summary.");
    }
}
