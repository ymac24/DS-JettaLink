#include "ui.h"
#include "qr_manager.h"
#include <stdio.h>
#include <math.h>
#include <string.h>

#define DEG2RAD (3.14159265f / 180.0f)

static C2D_TextBuf s_text_buf;
static bottom_tab_t s_active_tab = TAB_GAUGES;
static int s_editing_slot = -1;
static int s_pid_scroll_offset = 0;

void ui_init(void) {
    s_text_buf = C2D_TextBufNew(4096);
    s_active_tab = TAB_GAUGES;
    s_editing_slot = -1;
    s_pid_scroll_offset = 0;
}

void ui_cleanup(void) {
    if (s_text_buf) {
        C2D_TextBufDelete(s_text_buf);
        s_text_buf = NULL;
    }
}

static void draw_label(float x, float y, float z, float size, u32 color, const char* str) {
    layout_config_t* cfg = layout_get_current();
    float final_size = size * cfg->text_scale;
    C2D_Text text;
    C2D_TextBufClear(s_text_buf);
    C2D_TextParse(&text, s_text_buf, str);
    C2D_TextOptimize(&text);
    C2D_DrawText(&text, C2D_WithColor, x, y, z, final_size, final_size, color);
}

// -------------------------------------------------------------
// Gauge Rendering Helper
// -------------------------------------------------------------
static void draw_circular_gauge(float cx, float cy, float radius, float val, float min_val, float max_val,
                                float warn_val, float redline_val, const char* title, const char* unit,
                                float parallax_offset, const theme_palette_t* pal, float scale) {
    float r = radius * scale;
    float bg_x = cx - parallax_offset * 1.5f;

    C2D_DrawCircleSolid(bg_x, cy, 0.1f, r + (5.0f * scale), pal->cluster_bezel);
    C2D_DrawCircleSolid(bg_x, cy, 0.15f, r, pal->dial_face);
    C2D_DrawCircleSolid(bg_x, cy, 0.2f, r - (4.0f * scale), pal->dial_glow);

    float start_angle = 135.0f;
    float sweep_angle = 270.0f;
    int num_ticks = 10;

    for (int i = 0; i <= num_ticks; i++) {
        float frac = (float)i / (float)num_ticks;
        float rad = (start_angle + (frac * sweep_angle)) * DEG2RAD;
        float r_inner = r - ((i % 2 == 0) ? (14.0f * scale) : (8.0f * scale));
        float r_outer = r - (3.0f * scale);

        float x1 = bg_x + cosf(rad) * r_inner;
        float y1 = cy   + sinf(rad) * r_inner;
        float x2 = bg_x + cosf(rad) * r_outer;
        float y2 = cy   + sinf(rad) * r_outer;

        float tick_val = min_val + (frac * (max_val - min_val));
        u32 tick_col = (tick_val >= redline_val) ? pal->redline_color :
                       ((tick_val >= warn_val) ? pal->warn_color :
                       ((i % 2 == 0) ? pal->dial_tick_major : pal->dial_tick_minor));

        C2D_DrawLine(x1, y1, tick_col, x2, y2, tick_col, 2.0f * scale, 0.25f);
    }

    float needle_x = cx + parallax_offset * 2.5f;
    float clamped_val = (val < min_val) ? min_val : ((val > max_val) ? max_val : val);
    float val_frac = (clamped_val - min_val) / (max_val - min_val);
    float n_rad = (start_angle + (val_frac * sweep_angle)) * DEG2RAD;

    float needle_len = r - (8.0f * scale);
    float nx = needle_x + cosf(n_rad) * needle_len;
    float ny = cy       + sinf(n_rad) * needle_len;

    if (pal->needle_glow != 0) {
        C2D_DrawLine(needle_x, cy, pal->needle_glow, nx, ny, pal->needle_glow, (pal->needle_thickness + 3.0f) * scale, 0.38f);
    }
    C2D_DrawLine(needle_x, cy, pal->needle_color, nx, ny, pal->needle_color, pal->needle_thickness * scale, 0.4f);

    C2D_DrawCircleSolid(needle_x, cy, 0.45f, 10.0f * scale, pal->needle_center_cap);
    C2D_DrawCircleSolid(needle_x, cy, 0.46f, 5.0f * scale, pal->needle_color);

    char str_val[32];
    if (val >= 1000.0f) snprintf(str_val, sizeof(str_val), "%.0f", val);
    else snprintf(str_val, sizeof(str_val), "%.1f", val);

    draw_label(bg_x - (22.0f * scale), cy + (22.0f * scale), 0.5f, 0.55f, pal->text_primary, str_val);
    draw_label(bg_x - (16.0f * scale), cy - (28.0f * scale), 0.5f, 0.42f, pal->text_secondary, title);
    draw_label(bg_x - (12.0f * scale), cy + (40.0f * scale), 0.5f, 0.38f, pal->text_secondary, unit);
}

// -------------------------------------------------------------
// Layout 8: Full-Screen Satellite Navigation Map (Method 3)
// -------------------------------------------------------------
static void render_layout_nav_full(float slider, gfx3dSide_t side, const theme_palette_t* pal, layout_config_t* cfg) {
    // Top Turn Banner (Height: 50px)
    nav_render_turn_banner(0, 0, 400.0f, 50.0f);

    // Turn info text
    if (g_nav.is_navigating) {
        nav_step_t* step = &g_nav.steps[g_nav.current_step_index];
        char dist_buf[32];
        if (g_nav.distance_to_next_turn_m > 1609.0f) {
            snprintf(dist_buf, sizeof(dist_buf), "In %.1f mi", g_nav.distance_to_next_turn_m * 0.000621371f);
        } else {
            snprintf(dist_buf, sizeof(dist_buf), "In %.0f ft", g_nav.distance_to_next_turn_m * 3.28084f);
        }
        draw_label(55.0f, 10.0f, 0.5f, 0.50f, pal->text_primary, dist_buf);
        draw_label(55.0f, 26.0f, 0.5f, 0.42f, pal->text_secondary, step->street_name);

        // Speed badge in corner
        float spd = telemetry_get_value(PID_VEHICLE_SPEED, cfg->units);
        char spd_b[16];
        snprintf(spd_b, sizeof(spd_b), "%.0f %s", spd, telemetry_get_unit(PID_VEHICLE_SPEED, cfg->units));
        draw_label(320.0f, 14.0f, 0.5f, 0.60f, pal->needle_color, spd_b);
    } else {
        draw_label(30.0f, 16.0f, 0.5f, 0.48f, pal->text_primary, "GPS ACTIVE — NO ROUTE SET (Select destination on touch)");
    }

    // Moving Map Display (Height: 190px)
    nav_render_top_map(0, 50.0f, 400.0f, 190.0f, cfg->map_scale);
}

// -------------------------------------------------------------
// Layout 9: Split Screen (Left: Map/Turn, Right: Jetta Gauges)
// -------------------------------------------------------------
static void render_layout_nav_split(float slider, gfx3dSide_t side, const theme_palette_t* pal, layout_config_t* cfg) {
    float parallax = (side == GFX_LEFT ? -1.0f : 1.0f) * slider * 3.0f;

    // Left Half: Moving Map & Next Turn (200px wide)
    nav_render_top_map(0, 0, 196.0f, 185.0f, cfg->map_scale * 0.85f);
    nav_render_turn_banner(0, 185.0f, 196.0f, 55.0f);

    if (g_nav.is_navigating) {
        nav_step_t* step = &g_nav.steps[g_nav.current_step_index];
        draw_label(50.0f, 192.0f, 0.5f, 0.42f, pal->text_primary, nav_get_maneuver_text(step->maneuver));
        draw_label(50.0f, 208.0f, 0.5f, 0.38f, pal->text_secondary, step->street_name);
    } else {
        draw_label(20.0f, 202.0f, 0.5f, 0.40f, pal->text_secondary, "GPS Tracking Ready");
    }

    // Right Half: 2013 Jetta 2.5L Gauge Cluster (200px wide)
    // Speedometer Dial
    float spd = telemetry_get_value(PID_VEHICLE_SPEED, cfg->units);
    draw_circular_gauge(298.0f, 85.0f, 60.0f, spd, 0, 160, 85, 120, "SPEED",
                        telemetry_get_unit(PID_VEHICLE_SPEED, cfg->units), parallax, pal, cfg->gauge_scale * 0.85f);

    // Current Gear Box
    vag_gear_t gear = (vag_gear_t)(int)g_telemetry.values[PID_CURRENT_GEAR];
    C2D_DrawRectSolid(202.0f, 160.0f, 0.2f, 90.0f, 75.0f, pal->dial_face);
    draw_label(235.0f, 168.0f, 0.5f, 1.2f, pal->needle_color, telemetry_get_gear_string(gear));
    draw_label(210.0f, 214.0f, 0.5f, 0.38f, pal->text_secondary, "09G TRANSMISSION");

    // Engine RPM / Coolant Mini Block
    float rpm = telemetry_get_value(PID_ENGINE_RPM, cfg->units);
    float ect = telemetry_get_value(PID_COOLANT_TEMP, cfg->units);
    C2D_DrawRectSolid(300.0f, 160.0f, 0.2f, 96.0f, 75.0f, pal->dial_face);

    char r_buf[32], e_buf[32];
    snprintf(r_buf, sizeof(r_buf), "%.0f RPM", rpm);
    snprintf(e_buf, sizeof(e_buf), "ECT: %.0f%s", ect, telemetry_get_unit(PID_COOLANT_TEMP, cfg->units));
    draw_label(308.0f, 172.0f, 0.5f, 0.45f, (rpm >= 6200.0f) ? pal->redline_color : pal->text_primary, r_buf);
    draw_label(308.0f, 202.0f, 0.5f, 0.42f, pal->text_secondary, e_buf);
}

// -------------------------------------------------------------
// Layout 10: SD Jukebox Media Player + Telemetry Strip
// -------------------------------------------------------------
static void render_layout_jukebox(const theme_palette_t* pal, layout_config_t* cfg) {
    // Top Half: Jukebox Track Card
    C2D_DrawRectSolid(10.0f, 10.0f, 0.2f, 380.0f, 150.0f, pal->dial_face);
    C2D_DrawRectSolid(10.0f, 10.0f, 0.15f, 380.0f, 3.0f, pal->cluster_bezel);

    // Album Art Box (Left)
    C2D_DrawRectSolid(25.0f, 25.0f, 0.3f, 120.0f, 120.0f, pal->cluster_bezel);
    draw_label(45.0f, 75.0f, 0.5f, 0.50f, pal->text_secondary, "[ALBUM ART]");

    // Track Details (Right)
    audio_track_t* trk = &g_audio.playlist[g_audio.current_track_idx];
    draw_label(160.0f, 30.0f, 0.5f, 0.65f, pal->text_primary, trk->title);
    draw_label(160.0f, 58.0f, 0.5f, 0.50f, pal->needle_color, trk->artist);
    draw_label(160.0f, 82.0f, 0.5f, 0.42f, pal->text_secondary, trk->album);

    // Duration Bar
    float bar_w = 210.0f;
    float frac = (trk->duration_sec > 0) ? ((float)g_audio.current_time_sec / (float)trk->duration_sec) : 0.0f;
    if (frac > 1.0f) frac = 1.0f;

    C2D_DrawRectSolid(160.0f, 115.0f, 0.3f, bar_w, 6.0f, pal->dial_tick_minor);
    C2D_DrawRectSolid(160.0f, 115.0f, 0.4f, bar_w * frac, 6.0f, pal->needle_color);

    char time_str[32];
    snprintf(time_str, sizeof(time_str), "%u:%02u / %u:%02u",
             g_audio.current_time_sec / 60, g_audio.current_time_sec % 60,
             trk->duration_sec / 60, trk->duration_sec % 60);
    draw_label(160.0f, 126.0f, 0.5f, 0.38f, pal->text_secondary, time_str);

    // Bottom Half: Quick Engine Telemetry Strip
    C2D_DrawRectSolid(10.0f, 170.0f, 0.2f, 380.0f, 60.0f, pal->dial_face);
    float spd = telemetry_get_value(PID_VEHICLE_SPEED, cfg->units);
    float rpm = telemetry_get_value(PID_ENGINE_RPM, cfg->units);
    float ect = telemetry_get_value(PID_COOLANT_TEMP, cfg->units);
    float bat = telemetry_get_value(PID_BATTERY_VOLTAGE_ELM, cfg->units);
    vag_gear_t gear = (vag_gear_t)(int)g_telemetry.values[PID_CURRENT_GEAR];

    char s1[32], s2[32], s3[32], s4[32];
    snprintf(s1, sizeof(s1), "SPEED: %.0f %s", spd, telemetry_get_unit(PID_VEHICLE_SPEED, cfg->units));
    snprintf(s2, sizeof(s2), "RPM: %.0f", rpm);
    snprintf(s3, sizeof(s3), "GEAR: %s", telemetry_get_gear_string(gear));
    snprintf(s4, sizeof(s4), "COOLANT: %.0f%s | BATT: %.1fV", ect, telemetry_get_unit(PID_COOLANT_TEMP, cfg->units), bat);

    draw_label(25.0f, 180.0f, 0.5f, 0.48f, pal->text_primary, s1);
    draw_label(160.0f, 180.0f, 0.5f, 0.48f, pal->text_primary, s2);
    draw_label(290.0f, 180.0f, 0.5f, 0.48f, pal->needle_color, s3);
    draw_label(25.0f, 205.0f, 0.5f, 0.40f, pal->text_secondary, s4);
}

// -------------------------------------------------------------
// Top Screen Master Render Loop
// -------------------------------------------------------------
void ui_render_top_screen(gfxScreen_t screen, gfx3dSide_t side) {
    const theme_palette_t* pal = theme_get_palette();
    layout_config_t* cfg = layout_get_current();

    C2D_DrawRectSolid(0, 0, 0.0f, 400, 240, pal->bg_color);

    float slider = osGet3DSliderState();
    if (!pal->draw_3d_depth) slider = 0.0f;

    switch (cfg->style) {
        case LAYOUT_NAV_MAP_FULL:
            render_layout_nav_full(slider, side, pal, cfg);
            break;
        case LAYOUT_NAV_SPLIT_CLUSTER:
            render_layout_nav_split(slider, side, pal, cfg);
            break;
        case LAYOUT_JUKEBOX_HUD:
            render_layout_jukebox(pal, cfg);
            break;
        case LAYOUT_DUAL_DIAL:
            render_layout_nav_split(slider, side, pal, cfg); // Default fallback
            break;
        default:
            render_layout_nav_split(slider, side, pal, cfg);
            break;
    }
}

// -------------------------------------------------------------
// Bottom Screen Touch UI Tabs & Navigation Controls
// -------------------------------------------------------------
void ui_render_bottom_screen(void) {
    if (qr_manager_get_state() != QR_VIEW_NONE) {
        qr_manager_render_bottom_screen();
        return;
    }

    const theme_palette_t* pal = theme_get_palette();
    layout_config_t* cfg = layout_get_current();

    C2D_DrawRectSolid(0, 0, 0.0f, 320, 240, C2D_Color32(18, 22, 30, 255));

    // 6 Navigation Tabs across top
    const char* tab_names[TAB_COUNT] = { "GAUGES", "NAV", "MUSIC", "SCALE", "STYLE", "SHARE" };
    float tab_w = 320.0f / TAB_COUNT;

    for (int i = 0; i < TAB_COUNT; i++) {
        float tx = i * tab_w;
        u32 tab_bg = (i == (int)s_active_tab) ? C2D_Color32(45, 52, 68, 255) : C2D_Color32(25, 30, 40, 255);
        C2D_DrawRectSolid(tx, 0, 0.2f, tab_w - 2.0f, 28.0f, tab_bg);
        u32 text_col = (i == (int)s_active_tab) ? C2D_Color32(255, 255, 255, 255) : C2D_Color32(140, 150, 170, 255);
        draw_label(tx + 4.0f, 8.0f, 0.5f, 0.32f, text_col, tab_names[i]);
    }

    switch (s_active_tab) {
        case TAB_GAUGES: {
            C2D_DrawRectSolid(12, 36, 0.2f, 296, 26.0f, C2D_Color32(35, 42, 56, 255));
            char l_str[64];
            snprintf(l_str, sizeof(l_str), "Layout: %s  [TAP TO CYCLE]", layout_get_style_name(cfg->style));
            draw_label(20, 42, 0.5f, 0.38f, C2D_Color32(255, 255, 255, 255), l_str);

            C2D_DrawRectSolid(12, 68, 0.2f, 144, 26.0f, C2D_Color32(35, 42, 56, 255));
            draw_label(20, 74, 0.5f, 0.38f, C2D_Color32(255, 255, 255, 255),
                       (cfg->units == UNITS_IMPERIAL) ? "Units: IMPERIAL" : "Units: METRIC");

            C2D_DrawRectSolid(164, 68, 0.2f, 144, 26.0f, C2D_Color32(35, 42, 56, 255));
            draw_label(172, 74, 0.5f, 0.38f, C2D_Color32(0, 230, 100, 255), "CAN+GPS Live");

            // Live GPS Status Box
            C2D_DrawRectSolid(12, 102, 0.2f, 296, 45.0f, C2D_Color32(25, 32, 45, 255));
            int sats = (int)g_telemetry.values[PID_GPS_SATELLITES];
            float lat = g_telemetry.values[PID_GPS_LATITUDE];
            float lon = g_telemetry.values[PID_GPS_LONGITUDE];
            char g_s[64], g_c[64];
            snprintf(g_s, sizeof(g_s), "SATELLITES LOCKED: %d | FIX: %s", sats, (sats >= 4) ? "3D DGPS" : "SEARCHING");
            snprintf(g_c, sizeof(g_c), "LAT: %.4f° | LON: %.4f°", lat, lon);
            draw_label(20, 108, 0.5f, 0.38f, (sats >= 4) ? C2D_Color32(0, 230, 120, 255) : pal->warn_color, g_s);
            draw_label(20, 126, 0.5f, 0.38f, pal->text_secondary, g_c);

            // Jetta Engine Status
            draw_label(14, 156, 0.5f, 0.38f, pal->text_secondary, "2013 JETTA 2.5L SE TELEMETRY:");
            C2D_DrawRectSolid(12, 172, 0.2f, 296, 38.0f, C2D_Color32(30, 36, 48, 255));
            char j_str[64];
            snprintf(j_str, sizeof(j_str), "ECT: %.0f%s | ATF: %.0f%s | GEAR: %s | BAT: %.1fV",
                     telemetry_get_value(PID_COOLANT_TEMP, cfg->units), telemetry_get_unit(PID_COOLANT_TEMP, cfg->units),
                     telemetry_get_value(PID_ATF_TEMP, cfg->units), telemetry_get_unit(PID_ATF_TEMP, cfg->units),
                     telemetry_get_gear_string((vag_gear_t)(int)g_telemetry.values[PID_CURRENT_GEAR]),
                     telemetry_get_value(PID_BATTERY_VOLTAGE_ELM, cfg->units));
            draw_label(20, 184, 0.5f, 0.38f, pal->text_primary, j_str);
            break;
        }

        // Offline Address Navigation Tab (Method 3 + Hotspot Update)
        case TAB_NAVIGATION: {
            draw_label(14, 34, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "OFFLINE ADDRESS DESTINATIONS (Tap to Navigate):");

            // Saved / Offline Search Addresses
            static nav_search_result_t s_results[4];
            static int s_res_count = 0;
            if (s_res_count == 0) {
                s_res_count = nav_search_address_offline("Home", s_results, 4);
                if (s_res_count < 4) {
                    s_res_count = nav_search_address_offline("", s_results, 4);
                }
            }

            for (int i = 0; i < 3; i++) {
                float by = 54.0f + (i * 36.0f);
                C2D_DrawRectSolid(12, by, 0.2f, 296, 32.0f, C2D_Color32(35, 45, 65, 255));
                draw_label(22, by + 4.0f, 0.5f, 0.40f, C2D_Color32(0, 220, 255, 255), s_results[i].title);
                draw_label(22, by + 18.0f, 0.5f, 0.32f, pal->text_secondary, s_results[i].address_full);
            }

            // Route Action Buttons
            if (g_nav.is_navigating) {
                C2D_DrawRectSolid(12, 168, 0.2f, 144, 30.0f, C2D_Color32(200, 40, 40, 255));
                draw_label(30, 175, 0.5f, 0.40f, C2D_Color32(255, 255, 255, 255), "CANCEL ROUTE");
            } else {
                C2D_DrawRectSolid(12, 168, 0.2f, 144, 30.0f, C2D_Color32(30, 130, 220, 255));
                draw_label(30, 175, 0.5f, 0.40f, C2D_Color32(255, 255, 255, 255), "NAVIGATE HOME");
            }

            // User Requested Feature: Hotspot OTA Update Button
            C2D_DrawRectSolid(164, 168, 0.2f, 144, 30.0f, C2D_Color32(60, 160, 80, 255));
            draw_label(172, 175, 0.5f, 0.36f, C2D_Color32(255, 255, 255, 255), "HOTSPOT OTA UPDATE");

            // Status message
            draw_label(14, 210, 0.5f, 0.35f, pal->text_secondary, g_nav.ota_status);
            break;
        }

        // Local SD Card Music Jukebox Tab (Audio via 3.5mm Car AUX)
        case TAB_MUSIC_JUKEBOX: {
            draw_label(14, 34, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "SD CARD JUKEBOX (3.5mm AUX TO JETTA)");

            audio_track_t* trk = &g_audio.playlist[g_audio.current_track_idx];
            C2D_DrawRectSolid(12, 54, 0.2f, 296, 50.0f, C2D_Color32(30, 36, 50, 255));
            draw_label(22, 60, 0.5f, 0.48f, pal->text_primary, trk->title);
            draw_label(22, 80, 0.5f, 0.38f, pal->needle_color, trk->artist);

            // Transport Control Buttons
            // [ |<< PREV ]
            C2D_DrawRectSolid(20, 115, 0.2f, 80, 36.0f, C2D_Color32(40, 50, 70, 255));
            draw_label(42, 126, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "|<<");

            // [ PLAY / PAUSE ]
            u32 play_col = g_audio.is_playing ? C2D_Color32(220, 140, 0, 255) : C2D_Color32(0, 180, 100, 255);
            C2D_DrawRectSolid(120, 115, 0.2f, 80, 36.0f, play_col);
            draw_label(142, 126, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), g_audio.is_playing ? "PAUSE" : "PLAY");

            // [ NEXT >>| ]
            C2D_DrawRectSolid(220, 115, 0.2f, 80, 36.0f, C2D_Color32(40, 50, 70, 255));
            draw_label(242, 126, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), ">>|");

            // Volume Controls
            draw_label(20, 168, 0.5f, 0.40f, pal->text_secondary, "Volume:");
            C2D_DrawRectSolid(90, 162, 0.2f, 40, 26.0f, C2D_Color32(50, 60, 80, 255));
            draw_label(105, 167, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "-");

            char vol_s[16];
            snprintf(vol_s, sizeof(vol_s), "%.0f%%", g_audio.volume * 100.0f);
            draw_label(145, 168, 0.5f, 0.42f, C2D_Color32(0, 220, 255, 255), vol_s);

            C2D_DrawRectSolid(195, 162, 0.2f, 40, 26.0f, C2D_Color32(50, 60, 80, 255));
            draw_label(210, 167, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "+");

            // Hardware Shortcut Note
            draw_label(14, 205, 0.5f, 0.35f, pal->text_secondary,
                       "* Physical Tip: Press L/R shoulder buttons while driving to skip songs!");
            break;
        }

        // Sizing & Scaling Tab
        case TAB_SCALE: {
            draw_label(14, 34, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "GRAPHIC SIZING & SCALING OPTIONS");

            draw_label(16, 58, 0.5f, 0.38f, pal->text_secondary, "Gauge Size:");
            C2D_DrawRectSolid(135, 52, 0.2f, 32, 22, C2D_Color32(50, 60, 80, 255));
            draw_label(145, 56, 0.5f, 0.40f, C2D_Color32(255, 255, 255, 255), "-");
            char gs_str[16];
            snprintf(gs_str, sizeof(gs_str), "%.1fx", cfg->gauge_scale);
            draw_label(180, 58, 0.5f, 0.38f, C2D_Color32(0, 220, 255, 255), gs_str);
            C2D_DrawRectSolid(225, 52, 0.2f, 32, 22, C2D_Color32(50, 60, 80, 255));
            draw_label(235, 56, 0.5f, 0.40f, C2D_Color32(255, 255, 255, 255), "+");

            draw_label(16, 88, 0.5f, 0.38f, pal->text_secondary, "Map Zoom:");
            C2D_DrawRectSolid(135, 82, 0.2f, 32, 22, C2D_Color32(50, 60, 80, 255));
            draw_label(145, 86, 0.5f, 0.40f, C2D_Color32(255, 255, 255, 255), "-");
            char ms_str[16];
            snprintf(ms_str, sizeof(ms_str), "%.1fx", cfg->map_scale);
            draw_label(180, 88, 0.5f, 0.38f, C2D_Color32(0, 220, 255, 255), ms_str);
            C2D_DrawRectSolid(225, 82, 0.2f, 32, 22, C2D_Color32(50, 60, 80, 255));
            draw_label(235, 86, 0.5f, 0.40f, C2D_Color32(255, 255, 255, 255), "+");

            draw_label(16, 118, 0.5f, 0.38f, pal->text_secondary, "Text Scale:");
            C2D_DrawRectSolid(135, 112, 0.2f, 32, 22, C2D_Color32(50, 60, 80, 255));
            draw_label(145, 116, 0.5f, 0.40f, C2D_Color32(255, 255, 255, 255), "-");
            char ts_str[16];
            snprintf(ts_str, sizeof(ts_str), "%.1fx", cfg->text_scale);
            draw_label(180, 118, 0.5f, 0.38f, C2D_Color32(0, 220, 255, 255), ts_str);
            C2D_DrawRectSolid(225, 112, 0.2f, 32, 22, C2D_Color32(50, 60, 80, 255));
            draw_label(235, 116, 0.5f, 0.40f, C2D_Color32(255, 255, 255, 255), "+");

            // Reset Button
            C2D_DrawRectSolid(16, 175, 0.2f, 288, 28, C2D_Color32(40, 50, 70, 255));
            draw_label(65, 182, 0.5f, 0.40f, C2D_Color32(255, 255, 255, 255), "RESET ALL SCALES TO 1.0x");
            break;
        }

        case TAB_STYLES: {
            draw_label(14, 38, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "DASHBOARD THEMES & VISUALS");
            for (int i = 0; i < THEME_COUNT; i++) {
                float by = 64.0f + (i * 36.0f);
                bool is_active = (theme_get_current() == (dashboard_theme_id_t)i);
                u32 btn_col = is_active ? C2D_Color32(0, 150, 220, 255) : C2D_Color32(35, 42, 56, 255);
                C2D_DrawRectSolid(14, by, 0.2f, 292, 30.0f, btn_col);
                char t_str[64];
                snprintf(t_str, sizeof(t_str), "%s %s", theme_get_name((dashboard_theme_id_t)i), is_active ? "(ACTIVE)" : "");
                draw_label(24, by + 6.0f, 0.5f, 0.42f, C2D_Color32(255, 255, 255, 255), t_str);
            }
            break;
        }

        case TAB_SHARE_QR: {
            draw_label(14, 38, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "LAYOUT & SCALING QR SHARING");
            C2D_DrawRectSolid(14, 64, 0.2f, 292, 34.0f, C2D_Color32(0, 140, 200, 255));
            draw_label(45, 74, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "GENERATE LAYOUT QR CODE");

            C2D_DrawRectSolid(14, 108, 0.2f, 292, 34.0f, C2D_Color32(60, 160, 80, 255));
            draw_label(45, 118, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "SCAN QR WITH 3DS CAMERA");

            C2D_DrawRectSolid(14, 152, 0.2f, 292, 34.0f, C2D_Color32(45, 52, 68, 255));
            draw_label(60, 162, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "SAVE LAYOUT TO SD CARD");
            break;
        }

        default:
            break;
    }
}

// -------------------------------------------------------------
// Touch & Key Input Handling
// -------------------------------------------------------------
void ui_handle_touch(touchPosition touch, u32 kDown) {
    if (!(kDown & KEY_TOUCH)) return;

    if (qr_manager_get_state() != QR_VIEW_NONE) {
        qr_manager_close();
        return;
    }

    // Top Tabs
    if (touch.py < 28) {
        float tab_w = 320.0f / TAB_COUNT;
        int selected = (int)(touch.px / tab_w);
        if (selected >= 0 && selected < TAB_COUNT) {
            s_active_tab = (bottom_tab_t)selected;
        }
        return;
    }

    layout_config_t* cfg = layout_get_current();

    switch (s_active_tab) {
        case TAB_GAUGES:
            if (touch.py >= 36 && touch.py <= 62) {
                layout_cycle_style();
                layout_save_to_sd();
            } else if (touch.py >= 68 && touch.py <= 94 && touch.px < 160) {
                cfg->units = (cfg->units == UNITS_IMPERIAL) ? UNITS_METRIC : UNITS_IMPERIAL;
                layout_save_to_sd();
            }
            break;

        case TAB_NAVIGATION:
            // Destination items
            if (touch.py >= 54 && touch.py <= 86) {
                nav_start_route_to(30.2672f, -97.7431f, "Home");
            } else if (touch.py >= 90 && touch.py <= 122) {
                nav_start_route_to(30.2747f, -97.7404f, "Work / Office");
            } else if (touch.py >= 126 && touch.py <= 158) {
                nav_start_route_to(30.3120f, -97.7150f, "VW Service Center");
            }
            // Cancel Route / Navigate Home
            else if (touch.py >= 168 && touch.py <= 198 && touch.px < 160) {
                if (g_nav.is_navigating) nav_cancel_route();
                else nav_start_route_to(30.2672f, -97.7431f, "Home");
            }
            // Hotspot OTA Update Button
            else if (touch.py >= 168 && touch.py <= 198 && touch.px >= 160) {
                nav_trigger_hotspot_ota_update("all");
            }
            break;

        case TAB_MUSIC_JUKEBOX:
            // Prev track
            if (touch.py >= 115 && touch.py <= 151 && touch.px >= 20 && touch.px <= 100) {
                audio_prev();
            }
            // Play / Pause
            else if (touch.py >= 115 && touch.py <= 151 && touch.px >= 120 && touch.px <= 200) {
                audio_toggle();
            }
            // Next track
            else if (touch.py >= 115 && touch.py <= 151 && touch.px >= 220 && touch.px <= 300) {
                audio_next();
            }
            // Vol -
            else if (touch.py >= 162 && touch.py <= 188 && touch.px >= 90 && touch.px <= 130) {
                audio_set_volume(g_audio.volume - 0.1f);
            }
            // Vol +
            else if (touch.py >= 162 && touch.py <= 188 && touch.px >= 195 && touch.px <= 235) {
                audio_set_volume(g_audio.volume + 0.1f);
            }
            break;

        case TAB_SCALE:
            if (touch.py >= 52 && touch.py <= 74) {
                if (touch.px >= 135 && touch.px <= 167) layout_adjust_gauge_scale(-0.1f);
                else if (touch.px >= 225 && touch.px <= 257) layout_adjust_gauge_scale(+0.1f);
            } else if (touch.py >= 82 && touch.py <= 104) {
                if (touch.px >= 135 && touch.px <= 167) layout_adjust_map_scale(-0.1f);
                else if (touch.px >= 225 && touch.px <= 257) layout_adjust_map_scale(+0.1f);
            } else if (touch.py >= 112 && touch.py <= 134) {
                if (touch.px >= 135 && touch.px <= 167) layout_adjust_text_scale(-0.1f);
                else if (touch.px >= 225 && touch.px <= 257) layout_adjust_text_scale(+0.1f);
            } else if (touch.py >= 175 && touch.py <= 203) {
                cfg->gauge_scale = 1.0f;
                cfg->tile_scale = 1.0f;
                cfg->text_scale = 1.0f;
                cfg->model_3d_scale = 1.0f;
                cfg->shift_bar_scale = 1.0f;
                cfg->map_scale = 1.0f;
            }
            layout_save_to_sd();
            break;

        case TAB_STYLES:
            for (int i = 0; i < THEME_COUNT; i++) {
                float by = 64.0f + (i * 36.0f);
                if (touch.py >= by && touch.py <= by + 30.0f) {
                    theme_set((dashboard_theme_id_t)i);
                    cfg->theme = (dashboard_theme_id_t)i;
                    layout_save_to_sd();
                    break;
                }
            }
            break;

        case TAB_SHARE_QR:
            if (touch.py >= 64 && touch.py <= 98) qr_manager_show_current_layout();
            else if (touch.py >= 108 && touch.py <= 142) qr_manager_start_scanner();
            else if (touch.py >= 152 && touch.py <= 186) layout_save_to_sd();
            break;

        default:
            break;
    }
}

void ui_handle_keys(u32 kDown) {
    if (kDown & KEY_B) {
        if (qr_manager_get_state() != QR_VIEW_NONE) qr_manager_close();
    }
    // L / R Shoulder Button In-Car Hotkeys: Track Skip / Prev!
    if (kDown & (KEY_L | KEY_ZL)) {
        audio_prev();
    }
    if (kDown & (KEY_R | KEY_ZR)) {
        audio_next();
    }
    // X Button: Cycle theme
    if (kDown & KEY_X) {
        theme_cycle_next();
        layout_get_current()->theme = theme_get_current();
        layout_save_to_sd();
    }
    // Y Button: Cycle layout
    if (kDown & KEY_Y) {
        layout_cycle_style();
        layout_save_to_sd();
    }
}
