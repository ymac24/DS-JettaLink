#include "day_night_adapter.h"
#include "sound_synth.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

#define DN_DEG2RAD (3.14159265358979323846f / 180.0f)
#define DN_RAD2DEG (180.0f / 3.14159265358979323846f)

day_night_state_t g_day_night;

static uint32_t s_last_lcd_poll_ms = 0;
static uint32_t s_last_solar_poll_ms = 0;
static bool     s_solar_cached = false;

void day_night_init(void) {
    memset(&g_day_night, 0, sizeof(g_day_night));
    g_day_night.enabled = false;
    g_day_night.day_theme = THEME_VW_INDIGO;
    g_day_night.night_theme = THEME_STEALTH_OLED_RED;
    g_day_night.is_night_mode = false;
    g_day_night.solar_elevation_deg = 35.0f;
    g_day_night.internal_brightness_raw = 80;
    g_day_night.internal_brightness_pct = 50;
    g_day_night.glare_dim_alpha = 0;
    // Pro V3.1 Stealth Night Blackout & Auto-Prompt: STRICT DEFAULT OFF
    g_day_night.stealth_blackout_enabled    = false;
    g_day_night.stealth_auto_prompt_enabled = false;
    g_day_night.stealth_prompt_active       = false;
    g_day_night.stealth_prompt_dismissed    = false;
    s_last_lcd_poll_ms = 0;
    strncpy(g_day_night.active_reason, "MANUAL", sizeof(g_day_night.active_reason) - 1);

    Result rc = gspLcdInit();
    g_day_night.lcd_svc_ready = R_SUCCEEDED(rc);
}

void day_night_cleanup(void) {
    if (g_day_night.lcd_svc_ready) {
        gspLcdExit();
        g_day_night.lcd_svc_ready = false;
    }
}

void day_night_toggle_enabled(void) {
    g_day_night.enabled = !g_day_night.enabled;
    if (g_day_night.enabled) {
        theme_set(g_day_night.is_night_mode ? g_day_night.night_theme : g_day_night.day_theme);
    } else {
        g_day_night.glare_dim_alpha = 0;
        strncpy(g_day_night.active_reason, "MANUAL", sizeof(g_day_night.active_reason) - 1);
    }
}

void day_night_set_enabled(bool enabled) {
    g_day_night.enabled = enabled;
    if (g_day_night.enabled) {
        theme_set(g_day_night.is_night_mode ? g_day_night.night_theme : g_day_night.day_theme);
    } else {
        g_day_night.glare_dim_alpha = 0;
        strncpy(g_day_night.active_reason, "MANUAL", sizeof(g_day_night.active_reason) - 1);
    }
}

bool day_night_is_enabled(void) {
    return g_day_night.enabled;
}

void day_night_set_day_theme(dashboard_theme_id_t t) {
    if (t >= 0 && t < THEME_COUNT) {
        g_day_night.day_theme = t;
        if (g_day_night.enabled && !g_day_night.is_night_mode) {
            theme_set(g_day_night.day_theme);
        }
    }
}

void day_night_cycle_day_theme(void) {
    day_night_set_day_theme((dashboard_theme_id_t)((g_day_night.day_theme + 1) % THEME_COUNT));
}

dashboard_theme_id_t day_night_get_day_theme(void) {
    return g_day_night.day_theme;
}

void day_night_set_night_theme(dashboard_theme_id_t t) {
    if (t >= 0 && t < THEME_COUNT) {
        g_day_night.night_theme = t;
        if (g_day_night.enabled && g_day_night.is_night_mode) {
            theme_set(g_day_night.night_theme);
        }
    }
}

void day_night_cycle_night_theme(void) {
    day_night_set_night_theme((dashboard_theme_id_t)((g_day_night.night_theme + 1) % THEME_COUNT));
}

dashboard_theme_id_t day_night_get_night_theme(void) {
    return g_day_night.night_theme;
}

uint8_t day_night_get_glare_dim_alpha(void) {
    return g_day_night.glare_dim_alpha;
}

void day_night_set_stealth_enabled(bool enabled) {
    g_day_night.stealth_blackout_enabled = enabled;
    if (enabled) {
        g_day_night.stealth_prompt_active = false;
    }
}

void day_night_toggle_stealth(void) {
    day_night_set_stealth_enabled(!g_day_night.stealth_blackout_enabled);
}

bool day_night_is_stealth_enabled(void) {
    return g_day_night.stealth_blackout_enabled;
}

void day_night_set_stealth_auto_prompt_enabled(bool enabled) {
    g_day_night.stealth_auto_prompt_enabled = enabled;
    if (!enabled) {
        g_day_night.stealth_prompt_active = false;
    }
}

void day_night_toggle_stealth_auto_prompt(void) {
    day_night_set_stealth_auto_prompt_enabled(!g_day_night.stealth_auto_prompt_enabled);
}

bool day_night_is_stealth_auto_prompt_enabled(void) {
    return g_day_night.stealth_auto_prompt_enabled;
}

void day_night_stealth_prompt_accept(void) {
    g_day_night.stealth_prompt_active    = false;
    g_day_night.stealth_prompt_dismissed = false;
    g_day_night.stealth_blackout_enabled = true;
}

void day_night_stealth_prompt_dismiss(void) {
    g_day_night.stealth_prompt_active    = false;
    g_day_night.stealth_prompt_dismissed = true;
}

static float compute_solar_elevation_deg(float lat_deg, float lon_deg, int day_of_year, float local_hour_f) {
    (void)lon_deg;
    if (lat_deg < -85.0f || lat_deg > 85.0f || (lat_deg == 0.0f && lon_deg == 0.0f)) {
        lat_deg = 30.2672f;
    }
    if (day_of_year < 1 || day_of_year > 366) day_of_year = 180;
    if (local_hour_f < 0.0f || local_hour_f > 24.0f) local_hour_f = 12.0f;

    // Solar declination angle (degrees)
    float gamma = ((360.0f / 365.0f) * (float)(day_of_year - 81)) * DN_DEG2RAD;
    float decl_rad = (23.44f * sinf(gamma)) * DN_DEG2RAD;

    // Solar hour angle relative to local solar noon
    float hour_angle_rad = ((local_hour_f - 12.0f) * 15.0f) * DN_DEG2RAD;
    float lat_rad = lat_deg * DN_DEG2RAD;

    float sin_elev = sinf(lat_rad) * sinf(decl_rad) +
                     cosf(lat_rad) * cosf(decl_rad) * cosf(hour_angle_rad);
    if (sin_elev > 1.0f) sin_elev = 1.0f;
    if (sin_elev < -1.0f) sin_elev = -1.0f;

    return asinf(sin_elev) * DN_RAD2DEG;
}

void day_night_update(bool headlights_on, float gps_lat, float gps_lon,
                      int day_of_year, float local_hour_f) {
    u32 now_ms = osGetTime();

    // 1. Poll 3DS Internal Top LCD Backlight Brightness every 500ms
    if (g_day_night.lcd_svc_ready && (now_ms - s_last_lcd_poll_ms >= 500)) {
        s_last_lcd_poll_ms = now_ms;
        u32 raw = 0;
        if (R_SUCCEEDED(GSPLCD_GetBrightness(GSPLCD_SCREEN_TOP, &raw))) {
            g_day_night.internal_brightness_raw = raw;
            int pct = 50;
            if (raw <= 5) {
                pct = (int)raw * 20;
            } else {
                u32 clamped = raw;
                if (clamped < 16) clamped = 16;
                if (clamped > 172) clamped = 172;
                pct = ((int)(clamped - 16) * 100) / (172 - 16);
            }
            if (pct < 0) pct = 0;
            if (pct > 100) pct = 100;
            g_day_night.internal_brightness_pct = pct;
        }
    }

    // 2. GPS Solar Elevation & Sunset Check (throttled to every 5000ms)
    g_day_night.headlights_active = headlights_on;
    if (!s_solar_cached || (now_ms - s_last_solar_poll_ms >= 5000)) {
        s_last_solar_poll_ms = now_ms;
        s_solar_cached = true;
        g_day_night.solar_elevation_deg = compute_solar_elevation_deg(gps_lat, gps_lon, day_of_year, local_hour_f);
        g_day_night.solar_is_night = (g_day_night.solar_elevation_deg < 2.0f);
    }

    bool low_lcd_night = (g_day_night.internal_brightness_pct <= 25);
    bool time_is_night = (local_hour_f >= 20.5f || local_hour_f < 5.5f);
    bool want_night = headlights_on || g_day_night.solar_is_night || low_lcd_night;
    bool stealth_night_trigger = headlights_on || g_day_night.solar_is_night || time_is_night;

    // Pro V3.1 Stealth Night Blackout Auto-Prompt (based on Time + Sunset + Headlights)
    if (!stealth_night_trigger) {
        g_day_night.stealth_prompt_dismissed = false;
        g_day_night.stealth_prompt_active    = false;
    } else if (g_day_night.stealth_auto_prompt_enabled &&
               !g_day_night.stealth_blackout_enabled &&
               !g_day_night.stealth_prompt_dismissed &&
               !g_day_night.stealth_prompt_active) {
        g_day_night.stealth_prompt_active = true;
        if (headlights_on) {
            strncpy(g_day_night.stealth_prompt_reason, "HEADLIGHTS ON", sizeof(g_day_night.stealth_prompt_reason) - 1);
        } else if (g_day_night.solar_is_night) {
            strncpy(g_day_night.stealth_prompt_reason, "SOLAR SUNSET", sizeof(g_day_night.stealth_prompt_reason) - 1);
        } else {
            strncpy(g_day_night.stealth_prompt_reason, "NIGHT HOURS", sizeof(g_day_night.stealth_prompt_reason) - 1);
        }
        synth_trigger_driver_alert(DRIVER_ALERT_NAV_POST);
    }

    if (!g_day_night.enabled) {
        g_day_night.is_night_mode = want_night;
        g_day_night.glare_dim_alpha = 0;
        strncpy(g_day_night.active_reason, "MANUAL", sizeof(g_day_night.active_reason) - 1);
        return;
    }

    bool mode_changed = (want_night != g_day_night.is_night_mode);
    g_day_night.is_night_mode = want_night;

    if (headlights_on) {
        strncpy(g_day_night.active_reason, "NIGHT (HEADLIGHTS)", sizeof(g_day_night.active_reason) - 1);
    } else if (g_day_night.solar_is_night) {
        strncpy(g_day_night.active_reason, "NIGHT (SUNSET)", sizeof(g_day_night.active_reason) - 1);
    } else if (low_lcd_night) {
        strncpy(g_day_night.active_reason, "NIGHT (LOW LCD)", sizeof(g_day_night.active_reason) - 1);
    } else {
        strncpy(g_day_night.active_reason, "DAY (SOLAR)", sizeof(g_day_night.active_reason) - 1);
    }

    dashboard_theme_id_t target_theme = want_night ? g_day_night.night_theme : g_day_night.day_theme;
    if (mode_changed || theme_get_current() != target_theme) {
        theme_set(target_theme);
    }

    // 3. Anti-Glare Tint Veil: In night conditions when LCD backlight is high (> 55%), dim overlay slightly
    if (want_night && g_day_night.internal_brightness_pct > 55) {
        int excess = g_day_night.internal_brightness_pct - 55; // 1..45
        int alpha = 18 + (excess * 54) / 45;                   // 18..72
        if (alpha > 75) alpha = 75;
        g_day_night.glare_dim_alpha = (uint8_t)alpha;
    } else {
        g_day_night.glare_dim_alpha = 0;
    }
}
