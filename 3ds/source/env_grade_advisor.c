#include "env_grade_advisor.h"
#include "sound_synth.h"
#include "audio_player.h"
#include "theme.h"
#include "navigation.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

env_grade_state_t g_env_grade;

static C2D_TextBuf s_env_text_buf = NULL;
static bool s_baro_init = false;
static float s_last_sample_alt_m = 0.0f;
static float s_sample_dist_accum_m = 0.0f;
static float s_sample_timer_sec = 0.0f;
static bool s_prev_ice_alert_audible = false;
static bool s_prev_gear_advisory = false;
static vag_gear_t s_prev_suggested_gear = GEAR_DRIVE;

static void env_draw_label(float x, float y, float z, float size, u32 color, const char* str) {
    if (!s_env_text_buf || !str) return;
    C2D_Text text;
    C2D_TextParse(&text, s_env_text_buf, str);
    C2D_DrawText(&text, C2D_WithColor, x, y, z, size, size, color);
}

static void gear_to_short_str(vag_gear_t gear, char* out, size_t len) {
    switch (gear) {
        case GEAR_PARK:    snprintf(out, len, "P");  break;
        case GEAR_REVERSE: snprintf(out, len, "R");  break;
        case GEAR_NEUTRAL: snprintf(out, len, "N");  break;
        case GEAR_DRIVE:   snprintf(out, len, "D");  break;
        case GEAR_SPORT:   snprintf(out, len, "S");  break;
        case GEAR_M1:      snprintf(out, len, "M1"); break;
        case GEAR_M2:      snprintf(out, len, "M2"); break;
        case GEAR_M3:      snprintf(out, len, "M3"); break;
        case GEAR_M4:      snprintf(out, len, "M4"); break;
        case GEAR_M5:      snprintf(out, len, "M5"); break;
        case GEAR_M6:      snprintf(out, len, "M6"); break;
        default:           snprintf(out, len, "D");  break;
    }
}

void env_grade_init(void) {
    memset(&g_env_grade, 0, sizeof(g_env_grade));
    g_env_grade.black_ice_enabled = true;
    g_env_grade.grade_advisor_enabled = true;
    g_env_grade.ambient_temp_c = 18.0f;
    g_env_grade.ambient_temp_f = 64.4f;
    g_env_grade.baro_kpa = 101.3f;
    g_env_grade.baro_baseline_kpa = 101.3f;
    g_env_grade.altitude_m = 150.0f;
    g_env_grade.altitude_ft = 492.1f;
    g_env_grade.suggested_gear = GEAR_DRIVE;
    strncpy(g_env_grade.suggested_gear_str, "D", sizeof(g_env_grade.suggested_gear_str) - 1);
    strncpy(g_env_grade.ice_status_str, "Surface Dry (No Freeze Risk)", sizeof(g_env_grade.ice_status_str) - 1);
    strncpy(g_env_grade.gear_advisory_reason, "GRADE NORMAL - DRIVE (D)", sizeof(g_env_grade.gear_advisory_reason) - 1);

    for (int i = 0; i < ELEV_PROFILE_SAMPLES; i++) {
        g_env_grade.profile_alt_m[i] = 150.0f;
        g_env_grade.profile_grade_pct[i] = 0.0f;
    }

    s_baro_init = false;
    s_last_sample_alt_m = 150.0f;
    s_sample_dist_accum_m = 0.0f;
    s_sample_timer_sec = 0.0f;
    s_prev_ice_alert_audible = false;
    s_prev_gear_advisory = false;
    s_prev_suggested_gear = GEAR_DRIVE;

    if (!s_env_text_buf) {
        s_env_text_buf = C2D_TextBufNew(1024);
    }
}

void env_grade_cleanup(void) {
    if (s_env_text_buf) {
        C2D_TextBufDelete(s_env_text_buf);
        s_env_text_buf = NULL;
    }
}

void env_toggle_black_ice(void) {
    g_env_grade.black_ice_enabled = !g_env_grade.black_ice_enabled;
    if (!g_env_grade.black_ice_enabled) {
        g_env_grade.ice_warning_active = false;
        g_env_grade.ice_risk = ICE_RISK_NONE;
    }
}

void env_set_black_ice_enabled(bool enabled) {
    g_env_grade.black_ice_enabled = enabled;
    if (!enabled) {
        g_env_grade.ice_warning_active = false;
        g_env_grade.ice_risk = ICE_RISK_NONE;
    }
}

bool env_is_black_ice_enabled(void) {
    return g_env_grade.black_ice_enabled;
}

void env_toggle_grade_advisor(void) {
    g_env_grade.grade_advisor_enabled = !g_env_grade.grade_advisor_enabled;
    if (!g_env_grade.grade_advisor_enabled) {
        g_env_grade.gear_advisory_active = false;
    }
}

void env_set_grade_advisor_enabled(bool enabled) {
    g_env_grade.grade_advisor_enabled = enabled;
    if (!enabled) {
        g_env_grade.gear_advisory_active = false;
    }
}

bool env_is_grade_advisor_enabled(void) {
    return g_env_grade.grade_advisor_enabled;
}

void env_dismiss_alerts(void) {
    g_env_grade.ice_alert_dismissed = true;
}

void env_grade_set_live_weather(bool valid, float temp_c, float precip_mm, uint8_t wmo_code, float wind_kmh) {
    g_env_grade.live_weather_valid = valid;
    if (!valid) {
        g_env_grade.wx_freezing_precip = false;
        strncpy(g_env_grade.wx_summary_str, "WX: OFF", sizeof(g_env_grade.wx_summary_str) - 1);
        return;
    }
    g_env_grade.wx_temp_c    = temp_c;
    g_env_grade.wx_precip_mm = precip_mm;
    g_env_grade.wx_wmo_code  = wmo_code;
    g_env_grade.wx_wind_kmh  = wind_kmh;

    // WMO freezing drizzle/rain/snow codes (56,57,66,67,71..77,85,86) or precip near freezing
    bool is_frz_code = (wmo_code == 56 || wmo_code == 57 || wmo_code == 66 || wmo_code == 67 ||
                        (wmo_code >= 71 && wmo_code <= 77) || wmo_code == 85 || wmo_code == 86);
    g_env_grade.wx_freezing_precip = is_frz_code || (precip_mm > 0.05f && temp_c <= 2.5f);

    const char* cond = "CLEAR";
    if (is_frz_code) cond = "ICE/SNOW";
    else if (precip_mm > 0.1f || (wmo_code >= 51 && wmo_code <= 65) || (wmo_code >= 80 && wmo_code <= 82)) cond = "RAIN";
    else if (wmo_code >= 45 && wmo_code <= 48) cond = "FOG";
    else if (wmo_code >= 1 && wmo_code <= 3) cond = "CLOUDY";

    float temp_f = (temp_c * 1.8f) + 32.0f;
    float wind_mph = wind_kmh * 0.621371f;
    snprintf(g_env_grade.wx_summary_str, sizeof(g_env_grade.wx_summary_str),
             "WX: %s %.0fF | WND %.0fMPH", cond, temp_f, wind_mph);
}

void env_grade_update(float ambient_c, float baro_kpa, float gps_alt_m, float speed_mph,
                      vag_gear_t current_gear, float rotor_temp_f, float brake_bar, float dt_sec) {
    if (dt_sec <= 0.0f || dt_sec > 0.5f) dt_sec = 0.02f;

    // Fallback sensible defaults when PIDs are not populated yet
    if (baro_kpa < 50.0f || baro_kpa > 115.0f) baro_kpa = 101.3f;
    if (ambient_c < -45.0f || ambient_c > 65.0f) ambient_c = 18.0f;

    float ambient_f = (ambient_c * 1.8f) + 32.0f;
    g_env_grade.ambient_temp_c = ambient_c;
    g_env_grade.ambient_temp_f = ambient_f;
    g_env_grade.baro_kpa = baro_kpa;
    g_env_grade.altitude_m = gps_alt_m;
    g_env_grade.altitude_ft = gps_alt_m * 3.28084f;

    if (!s_baro_init) {
        g_env_grade.baro_baseline_kpa = baro_kpa;
        s_last_sample_alt_m = gps_alt_m;
        for (int i = 0; i < ELEV_PROFILE_SAMPLES; i++) {
            g_env_grade.profile_alt_m[i] = gps_alt_m;
        }
        s_baro_init = true;
    }

    // Slow barometric trend baseline (tracks synoptic pressure shifts over minutes)
    g_env_grade.baro_baseline_kpa = (g_env_grade.baro_baseline_kpa * 0.998f) + (baro_kpa * 0.002f);
    g_env_grade.baro_delta_kpa = baro_kpa - g_env_grade.baro_baseline_kpa;

    float speed_mps = speed_mph * 0.44704f;
    s_sample_dist_accum_m += speed_mps * dt_sec;
    s_sample_timer_sec += dt_sec;

    // -------------------------------------------------------------------------
    // C.2 Elevation Profile & Grade Calculation
    // -------------------------------------------------------------------------
    if (s_sample_dist_accum_m >= 15.0f || s_sample_timer_sec >= 0.5f) {
        float horiz_m = (s_sample_dist_accum_m >= 3.0f) ? s_sample_dist_accum_m : 15.0f;
        float d_alt = gps_alt_m - s_last_sample_alt_m;
        g_env_grade.elev_delta_m = d_alt;

        float inst_grade = (d_alt / horiz_m) * 100.0f;
        if (inst_grade > 18.0f) inst_grade = 18.0f;
        if (inst_grade < -18.0f) inst_grade = -18.0f;

        // Smoothed grade
        g_env_grade.current_grade_pct = (g_env_grade.current_grade_pct * 0.65f) + (inst_grade * 0.35f);

        // Estimate upcoming trend from rate of grade change + nav lookahead
        float prev_grade = g_env_grade.profile_grade_pct[g_env_grade.profile_head];
        float trend = g_env_grade.current_grade_pct + (g_env_grade.current_grade_pct - prev_grade) * 0.5f;
        if (trend > 18.0f) trend = 18.0f;
        if (trend < -18.0f) trend = -18.0f;
        g_env_grade.upcoming_grade_pct = trend;

        g_env_grade.profile_head = (g_env_grade.profile_head + 1) % ELEV_PROFILE_SAMPLES;
        g_env_grade.profile_alt_m[g_env_grade.profile_head] = gps_alt_m;
        g_env_grade.profile_grade_pct[g_env_grade.profile_head] = g_env_grade.current_grade_pct;

        s_last_sample_alt_m = gps_alt_m;
        s_sample_dist_accum_m = 0.0f;
        s_sample_timer_sec = 0.0f;
    }

    // -------------------------------------------------------------------------
    // C.1 Barometric & Ambient Road Black Ice Warning
    // -------------------------------------------------------------------------
    if (g_env_grade.black_ice_enabled) {
        if (ambient_f > 39.0f && !g_env_grade.wx_freezing_precip) {
            // Clear warning with 2F hysteresis above 37F threshold
            g_env_grade.ice_risk = ICE_RISK_NONE;
            g_env_grade.ice_warning_active = false;
            g_env_grade.bridge_or_pass_alert = false;
            g_env_grade.ice_alert_dismissed = false;
            s_prev_ice_alert_audible = false;
            snprintf(g_env_grade.ice_status_str, sizeof(g_env_grade.ice_status_str),
                     "Surface Dry (%.1fF | %.1f kPa)", ambient_f, baro_kpa);
        } else if (ambient_f <= 37.0f || g_env_grade.wx_freezing_precip) {
            g_env_grade.ice_warning_active = true;
            g_env_grade.ice_risk = ICE_RISK_WATCH;
            g_env_grade.bridge_or_pass_alert = false;

            if (ambient_f <= 34.0f || baro_kpa < 100.5f || g_env_grade.baro_delta_kpa < -0.15f ||
                (g_env_grade.live_weather_valid && g_env_grade.wx_precip_mm > 0.05f) ||
                g_env_grade.wx_freezing_precip) {
                g_env_grade.ice_risk = ICE_RISK_WARNING;
            }
            if (gps_alt_m >= 900.0f || (fabsf(g_env_grade.elev_delta_m) > 8.0f && speed_mph > 25.0f) ||
                g_env_grade.wx_freezing_precip) {
                g_env_grade.ice_risk = ICE_RISK_BRIDGE_SEVERE;
                g_env_grade.bridge_or_pass_alert = true;
            }

            if (g_env_grade.ice_risk == ICE_RISK_BRIDGE_SEVERE) {
                snprintf(g_env_grade.ice_status_str, sizeof(g_env_grade.ice_status_str),
                         "BLACK ICE PASS/BRIDGE %.1fF (%.0f ft)", ambient_f, g_env_grade.altitude_ft);
            } else if (g_env_grade.ice_risk == ICE_RISK_WARNING) {
                snprintf(g_env_grade.ice_status_str, sizeof(g_env_grade.ice_status_str),
                         "BLACK ICE WARN %.1fF (BARO %.1f kPa)", ambient_f, baro_kpa);
            } else {
                snprintf(g_env_grade.ice_status_str, sizeof(g_env_grade.ice_status_str),
                         "ICE WATCH %.1fF (<=37F THRESHOLD)", ambient_f);
            }

            bool should_beep = (g_env_grade.ice_risk >= ICE_RISK_WARNING) && !g_env_grade.ice_alert_dismissed;
            if (should_beep && !s_prev_ice_alert_audible) {
                synth_trigger_driver_alert(DRIVER_ALERT_BLACK_ICE);
                audio_duck_start();
            }
            s_prev_ice_alert_audible = should_beep;
        }
    } else {
        g_env_grade.ice_risk = ICE_RISK_NONE;
        g_env_grade.ice_warning_active = false;
        g_env_grade.bridge_or_pass_alert = false;
        s_prev_ice_alert_audible = false;
        snprintf(g_env_grade.ice_status_str, sizeof(g_env_grade.ice_status_str), "Black Ice Monitor OFF");
    }

    // -------------------------------------------------------------------------
    // C.2 Suggested 09G Transmission Gear Advisor (Engine Braking & Anti-Hunt)
    // -------------------------------------------------------------------------
    if (g_env_grade.grade_advisor_enabled) {
        (void)current_gear;
        float eff_grade = (fabsf(g_env_grade.upcoming_grade_pct) > fabsf(g_env_grade.current_grade_pct)) ?
                          g_env_grade.upcoming_grade_pct : g_env_grade.current_grade_pct;

        vag_gear_t rec = GEAR_DRIVE;
        bool adv = false;

        if (eff_grade <= -4.5f) {
            // Descent: Recommend Tiptronic manual lower gear for engine braking & brake rotor cooling
            bool heavy_descent = (eff_grade <= -8.0f) || (eff_grade <= -6.0f && rotor_temp_f > 450.0f) || (brake_bar > 22.0f && eff_grade <= -5.5f);
            if (heavy_descent) {
                if (speed_mph < 30.0f) rec = GEAR_M2;
                else if (speed_mph < 50.0f) rec = GEAR_M3;
                else rec = GEAR_M4;
            } else {
                if (speed_mph < 25.0f) rec = GEAR_M2;
                else if (speed_mph < 45.0f) rec = GEAR_M3;
                else if (speed_mph < 65.0f) rec = GEAR_M4;
                else rec = GEAR_M5;
            }
            adv = true;
            gear_to_short_str(rec, g_env_grade.suggested_gear_str, sizeof(g_env_grade.suggested_gear_str));
            snprintf(g_env_grade.gear_advisory_reason, sizeof(g_env_grade.gear_advisory_reason),
                     "DESCENT %.1f%%: SHIFT %s (ENG BRAKE)", eff_grade, g_env_grade.suggested_gear_str);
        } else if (eff_grade >= 5.0f) {
            // Steep Climb: Prevent 09G torque converter lugging / gear hunting
            if (eff_grade >= 7.5f) {
                if (speed_mph < 35.0f) rec = GEAR_M3;
                else if (speed_mph < 55.0f) rec = GEAR_M4;
                else rec = GEAR_SPORT;
            } else {
                if (speed_mph < 55.0f) rec = GEAR_M4;
                else rec = GEAR_M5;
            }
            adv = true;
            gear_to_short_str(rec, g_env_grade.suggested_gear_str, sizeof(g_env_grade.suggested_gear_str));
            snprintf(g_env_grade.gear_advisory_reason, sizeof(g_env_grade.gear_advisory_reason),
                     "CLIMB +%.1f%%: HOLD %s (NO HUNT)", eff_grade, g_env_grade.suggested_gear_str);
        } else {
            rec = GEAR_DRIVE;
            adv = false;
            gear_to_short_str(rec, g_env_grade.suggested_gear_str, sizeof(g_env_grade.suggested_gear_str));
            snprintf(g_env_grade.gear_advisory_reason, sizeof(g_env_grade.gear_advisory_reason),
                     "GRADE NORMAL (%.1f%%) - DRIVE (D)", eff_grade);
        }

        g_env_grade.suggested_gear = rec;
        g_env_grade.gear_advisory_active = adv;

        if (adv && (!s_prev_gear_advisory || rec < s_prev_suggested_gear)) {
            synth_trigger_driver_alert(DRIVER_ALERT_GRADE_GEAR);
        }
        s_prev_gear_advisory = adv;
        s_prev_suggested_gear = rec;
    } else {
        g_env_grade.gear_advisory_active = false;
        g_env_grade.suggested_gear = GEAR_DRIVE;
        strncpy(g_env_grade.suggested_gear_str, "D", sizeof(g_env_grade.suggested_gear_str) - 1);
        strncpy(g_env_grade.gear_advisory_reason, "Grade Advisor OFF", sizeof(g_env_grade.gear_advisory_reason) - 1);
        s_prev_gear_advisory = false;
    }
}

void env_render_elevation_strip(float x, float y, float w, float h, float parallax_x, units_system_t units) {
    if (!g_env_grade.grade_advisor_enabled) return;
    if (s_env_text_buf) C2D_TextBufClear(s_env_text_buf);

    float sx = x + parallax_x;
    C2D_DrawRectSolid(sx, y, 0.50f, w, h, C2D_Color32(14, 20, 32, 235));
    C2D_DrawRectSolid(sx, y, 0.49f, w, 1.5f, C2D_Color32(60, 140, 220, 255));

    // Find min/max elevation in rolling buffer for clean vertical scaling
    float min_a = g_env_grade.profile_alt_m[0];
    float max_a = g_env_grade.profile_alt_m[0];
    for (int i = 1; i < ELEV_PROFILE_SAMPLES; i++) {
        if (g_env_grade.profile_alt_m[i] < min_a) min_a = g_env_grade.profile_alt_m[i];
        if (g_env_grade.profile_alt_m[i] > max_a) max_a = g_env_grade.profile_alt_m[i];
    }
    float span = max_a - min_a;
    if (span < 20.0f) span = 20.0f;

    float plot_x = sx + 6.0f;
    float plot_w = w - 92.0f; // Leave right side for 09G REC Gear badge
    if (plot_w < 40.0f) plot_w = 40.0f;
    float plot_y = y + 14.0f;
    float plot_h = h - 18.0f;
    if (plot_h < 10.0f) plot_h = 10.0f;
    float bar_w = (plot_w / (float)ELEV_PROFILE_SAMPLES) - 1.0f;
    if (bar_w < 1.5f) bar_w = 1.5f;

    for (int i = 0; i < ELEV_PROFILE_SAMPLES; i++) {
        int idx = (g_env_grade.profile_head + 1 + i) % ELEV_PROFILE_SAMPLES;
        float norm = (g_env_grade.profile_alt_m[idx] - min_a) / span;
        float gr = g_env_grade.profile_grade_pct[idx];
        float bh = 3.0f + norm * (plot_h - 4.0f);
        float bx = plot_x + ((float)i / (float)ELEV_PROFILE_SAMPLES) * plot_w;
        float by = plot_y + plot_h - bh;

        u32 col = C2D_Color32(40, 200, 110, 230); // Flat green
        if (gr >= 5.0f) col = C2D_Color32(255, 165, 30, 240); // Steep climb amber
        else if (gr <= -4.5f) col = C2D_Color32(40, 195, 255, 240); // Descent engine-brake cyan
        C2D_DrawRectSolid(bx, by, 0.54f, bar_w, bh, col);
    }

    // Header text: Grade & Altitude
    char info[64];
    if (units == UNITS_IMPERIAL) {
        snprintf(info, sizeof(info), "GRADE %+.1f%% | ALT %.0fft | %.0fF",
                 g_env_grade.current_grade_pct, g_env_grade.altitude_ft, g_env_grade.ambient_temp_f);
    } else {
        snprintf(info, sizeof(info), "GRADE %+.1f%% | ALT %.0fm | %.0fC",
                 g_env_grade.current_grade_pct, g_env_grade.altitude_m, g_env_grade.ambient_temp_c);
    }
    env_draw_label(sx + 6.0f, y + 2.0f, 0.58f, 0.28f, C2D_Color32(220, 235, 255, 255), info);

    // Suggested 09G Gear Badge on Right Side
    float gx = sx + w - 80.0f;
    float gy = y + 4.0f;
    float gw = 74.0f;
    float gh = h - 8.0f;
    u32 badge_col = g_env_grade.gear_advisory_active ?
                    C2D_Color32(215, 120, 15, 245) : C2D_Color32(28, 52, 42, 235);
    u32 border_col = g_env_grade.gear_advisory_active ?
                     C2D_Color32(255, 225, 60, 255) : C2D_Color32(60, 200, 120, 255);
    C2D_DrawRectSolid(gx - 1.0f, gy - 1.0f, 0.55f, gw + 2.0f, gh + 2.0f, border_col);
    C2D_DrawRectSolid(gx, gy, 0.56f, gw, gh, badge_col);

    char g_buf[24];
    snprintf(g_buf, sizeof(g_buf), "09G [%s]", g_env_grade.suggested_gear_str);
    env_draw_label(gx + 5.0f, gy + (gh * 0.25f), 0.60f, 0.36f, C2D_Color32(255, 255, 255, 255), g_buf);
}
