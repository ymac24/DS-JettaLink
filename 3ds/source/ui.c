#include "ui.h"
#include "qr_manager.h"
#include <stdio.h>
#include <math.h>
#include <string.h>

#define DEG2RAD (3.14159265f / 180.0f)

static C2D_TextBuf s_text_buf;
static bottom_tab_t s_active_tab = TAB_GAUGES;
static int s_editing_slot = -1; // -1 if not currently picking a PID for a slot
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

// Draw text helper
static void draw_label(float x, float y, float z, float size, u32 color, const char* str) {
    C2D_Text text;
    C2D_TextBufClear(s_text_buf);
    C2D_TextParse(&text, s_text_buf, str);
    C2D_TextOptimize(&text);
    C2D_DrawText(&text, C2D_WithColor, x, y, z, size, size, color);
}

// Draw a single circular dial gauge (Tachometer or Speedometer)
static void draw_circular_gauge(float cx, float cy, float radius, float val, float min_val, float max_val,
                                float warn_val, float redline_val, const char* title, const char* unit,
                                float parallax_offset, const theme_palette_t* pal) {
    // Parallax background offset
    float bg_x = cx - parallax_offset * 1.5f;

    // Outer Bezel
    C2D_DrawCircleSolid(bg_x, cy, 0.1f, radius + 5.0f, pal->cluster_bezel);
    // Face plate
    C2D_DrawCircleSolid(bg_x, cy, 0.15f, radius, pal->dial_face);
    // Backlight Ambient Glow
    C2D_DrawCircleSolid(bg_x, cy, 0.2f, radius - 4.0f, pal->dial_glow);

    // Angular sweep: from 225 degrees (bottom-left) to -45 degrees (bottom-right) -> 270 degree total sweep
    float start_angle = 135.0f;
    float sweep_angle = 270.0f;
    int num_ticks = 10;

    // Draw scale ticks
    for (int i = 0; i <= num_ticks; i++) {
        float frac = (float)i / (float)num_ticks;
        float angle_deg = start_angle + (frac * sweep_angle);
        float rad = angle_deg * DEG2RAD;

        float r_inner = radius - ((i % 2 == 0) ? 14.0f : 8.0f);
        float r_outer = radius - 3.0f;

        float x1 = bg_x + cosf(rad) * r_inner;
        float y1 = cy   + sinf(rad) * r_inner;
        float x2 = bg_x + cosf(rad) * r_outer;
        float y2 = cy   + sinf(rad) * r_outer;

        float tick_val = min_val + (frac * (max_val - min_val));
        u32 tick_col = (tick_val >= redline_val) ? pal->redline_color :
                       ((tick_val >= warn_val) ? pal->warn_color :
                       ((i % 2 == 0) ? pal->dial_tick_major : pal->dial_tick_minor));

        C2D_DrawLine(x1, y1, tick_col, x2, y2, tick_col, 2.0f, 0.25f);
    }

    // Needle calculation (floating with positive parallax)
    float needle_x = cx + parallax_offset * 2.5f;
    float clamped_val = (val < min_val) ? min_val : ((val > max_val) ? max_val : val);
    float val_frac = (clamped_val - min_val) / (max_val - min_val);
    float needle_angle = start_angle + (val_frac * sweep_angle);
    float n_rad = needle_angle * DEG2RAD;

    float needle_len = radius - 8.0f;
    float nx = needle_x + cosf(n_rad) * needle_len;
    float ny = cy       + sinf(n_rad) * needle_len;

    // Draw needle glow halo & needle
    if (pal->needle_glow != 0) {
        C2D_DrawLine(needle_x, cy, pal->needle_glow, nx, ny, pal->needle_glow, pal->needle_thickness + 3.0f, 0.38f);
    }
    C2D_DrawLine(needle_x, cy, pal->needle_color, nx, ny, pal->needle_color, pal->needle_thickness, 0.4f);

    // Center Hub Cap
    C2D_DrawCircleSolid(needle_x, cy, 0.45f, 10.0f, pal->needle_center_cap);
    C2D_DrawCircleSolid(needle_x, cy, 0.46f, 5.0f, pal->needle_color);

    // Value reading and Title
    char str_val[32];
    if (val >= 1000.0f) {
        snprintf(str_val, sizeof(str_val), "%.0f", val);
    } else {
        snprintf(str_val, sizeof(str_val), "%.1f", val);
    }
    draw_label(bg_x - 22.0f, cy + 24.0f, 0.5f, 0.55f, pal->text_primary, str_val);
    draw_label(bg_x - 16.0f, cy - 30.0f, 0.5f, 0.45f, pal->text_secondary, title);
    draw_label(bg_x - 12.0f, cy + 42.0f, 0.5f, 0.38f, pal->text_secondary, unit);
}

// Layout 0: Classic Dual Dials + Center MFA Screen (Mk6 Jetta Style)
static void render_layout_dual_dial(float slider, gfx3dSide_t side, const theme_palette_t* pal, layout_config_t* cfg) {
    float parallax = (side == GFX_LEFT ? -1.0f : 1.0f) * slider * 4.0f;

    // Gauge Slot 0: Left Dial (RPM)
    obd_pid_id_t pid_l = cfg->slot_pids[0];
    const pid_metadata_t* meta_l = telemetry_get_metadata(pid_l);
    float val_l = telemetry_get_value(pid_l, cfg->units);
    draw_circular_gauge(100.0f, 120.0f, 85.0f, val_l, meta_l->min_val, meta_l->max_val,
                        meta_l->warn_val, meta_l->redline_val, meta_l->short_name,
                        telemetry_get_unit(pid_l, cfg->units), parallax, pal);

    // Gauge Slot 1: Right Dial (Speed)
    obd_pid_id_t pid_r = cfg->slot_pids[1];
    const pid_metadata_t* meta_r = telemetry_get_metadata(pid_r);
    float val_r = telemetry_get_value(pid_r, cfg->units);
    draw_circular_gauge(300.0f, 120.0f, 85.0f, val_r, meta_r->min_val, meta_r->max_val,
                        meta_r->warn_val, meta_r->redline_val, meta_r->short_name,
                        telemetry_get_unit(pid_r, cfg->units), parallax, pal);

    // Center Multi-Function Display (MFA LCD screen)
    float mfa_x = 195.0f;
    C2D_DrawRectSolid(mfa_x - 30.0f, 45.0f, 0.2f, 70.0f, 150.0f, pal->mfa_screen_bg);
    C2D_DrawRectSolid(mfa_x - 32.0f, 43.0f, 0.18f, 74.0f, 154.0f, pal->cluster_bezel);

    // Slot 2: Center Top (e.g. Coolant Temp)
    obd_pid_id_t pid_c1 = cfg->slot_pids[2];
    const pid_metadata_t* meta_c1 = telemetry_get_metadata(pid_c1);
    float val_c1 = telemetry_get_value(pid_c1, cfg->units);
    char buf1[32];
    snprintf(buf1, sizeof(buf1), "%.0f %s", val_c1, telemetry_get_unit(pid_c1, cfg->units));
    draw_label(mfa_x - 24.0f, 55.0f, 0.5f, 0.40f, pal->text_secondary, meta_c1->short_name);
    draw_label(mfa_x - 24.0f, 70.0f, 0.5f, 0.48f, pal->mfa_screen_text, buf1);

    // Divider line
    C2D_DrawLine(mfa_x - 26.0f, 96.0f, pal->dial_tick_minor, mfa_x + 36.0f, 96.0f, pal->dial_tick_minor, 1.0f, 0.5f);

    // Slot 3: Center Bottom (e.g. Battery Voltage or Fuel)
    obd_pid_id_t pid_c2 = cfg->slot_pids[3];
    const pid_metadata_t* meta_c2 = telemetry_get_metadata(pid_c2);
    float val_c2 = telemetry_get_value(pid_c2, cfg->units);
    char buf2[32];
    snprintf(buf2, sizeof(buf2), "%.1f %s", val_c2, telemetry_get_unit(pid_c2, cfg->units));
    draw_label(mfa_x - 24.0f, 105.0f, 0.5f, 0.40f, pal->text_secondary, meta_c2->short_name);
    draw_label(mfa_x - 24.0f, 120.0f, 0.5f, 0.48f, pal->mfa_screen_text, buf2);

    // Check Engine Light Warning Icon
    if (g_telemetry.cel_active || g_telemetry.dtc_count > 0) {
        C2D_DrawRectSolid(mfa_x - 18.0f, 150.0f, 0.5f, 45.0f, 22.0f, C2D_Color32(255, 140, 0, 220));
        draw_label(mfa_x - 14.0f, 154.0f, 0.6f, 0.42f, C2D_Color32(0, 0, 0, 255), "CHECK");
    } else {
        draw_label(mfa_x - 20.0f, 158.0f, 0.5f, 0.38f, pal->text_secondary, "CEL: OK");
    }

    // Connection badge
    draw_label(mfa_x - 24.0f, 180.0f, 0.5f, 0.32f, pal->text_secondary,
               (g_telemetry.conn_status == CONN_CONNECTED) ? "ONLINE" : "OFFLINE");
}

// Layout 1: Quad Digital Tiles
static void render_layout_quad_tiles(const theme_palette_t* pal, layout_config_t* cfg) {
    float tile_w = 180.0f;
    float tile_h = 100.0f;

    for (int i = 0; i < 4; i++) {
        float tx = (i % 2 == 0) ? 14.0f : 206.0f;
        float ty = (i < 2) ? 14.0f : 124.0f;

        obd_pid_id_t pid = cfg->slot_pids[i];
        const pid_metadata_t* meta = telemetry_get_metadata(pid);
        float val = telemetry_get_value(pid, cfg->units);

        // Tile background
        C2D_DrawRectSolid(tx, ty, 0.2f, tile_w, tile_h, pal->dial_face);
        C2D_DrawRectSolid(tx, ty, 0.15f, tile_w, 2.0f, pal->cluster_bezel);

        // Header: Title & Unit
        draw_label(tx + 10.0f, ty + 8.0f, 0.5f, 0.45f, pal->text_secondary, meta->long_name);
        draw_label(tx + 120.0f, ty + 40.0f, 0.5f, 0.42f, pal->text_secondary, telemetry_get_unit(pid, cfg->units));

        // Big numeric readout
        char val_str[32];
        if (val >= 1000.0f) snprintf(val_str, sizeof(val_str), "%.0f", val);
        else snprintf(val_str, sizeof(val_str), "%.1f", val);
        draw_label(tx + 10.0f, ty + 30.0f, 0.5f, 0.85f, pal->text_primary, val_str);

        // Horizontal level progress bar
        float frac = (val - meta->min_val) / (meta->max_val - meta->min_val);
        if (frac < 0.0f) frac = 0.0f;
        if (frac > 1.0f) frac = 1.0f;

        float bar_w = tile_w - 20.0f;
        C2D_DrawRectSolid(tx + 10.0f, ty + 80.0f, 0.3f, bar_w, 8.0f, pal->dial_tick_minor);
        u32 bar_col = (val >= meta->redline_val) ? pal->redline_color :
                      ((val >= meta->warn_val) ? pal->warn_color : pal->needle_color);
        C2D_DrawRectSolid(tx + 10.0f, ty + 80.0f, 0.4f, bar_w * frac, 8.0f, bar_col);
    }
}

// Layout 2: Race Shift Light Cluster
static void render_layout_race_sweep(const theme_palette_t* pal, layout_config_t* cfg) {
    float rpm = telemetry_get_value(PID_ENGINE_RPM, cfg->units);
    float redline = 6200.0f; // Jetta 2.5L 07K Redline

    // 10-Segment LED Shift Light Bar across the top
    int leds = 10;
    float led_w = 34.0f;
    float led_gap = 4.0f;
    float start_x = 10.0f;

    for (int i = 0; i < leds; i++) {
        float thresh = 2500.0f + (float)i * ((redline - 2500.0f) / (float)leds);
        bool lit = (rpm >= thresh);

        u32 col = pal->shift_led_off;
        if (lit) {
            if (i < 4) col = pal->shift_led_green;
            else if (i < 7) col = pal->shift_led_yellow;
            else if (i < 9) col = pal->shift_led_red;
            else col = (osGetTime() % 200 < 100) ? pal->shift_led_flash : pal->shift_led_red;
        }

        C2D_DrawRectSolid(start_x + (i * (led_w + led_gap)), 10.0f, 0.4f, led_w, 14.0f, col);
    }

    // Huge Center Digital Speed
    float spd = telemetry_get_value(PID_VEHICLE_SPEED, cfg->units);
    char spd_str[16];
    snprintf(spd_str, sizeof(spd_str), "%.0f", spd);
    draw_label(155.0f, 50.0f, 0.5f, 1.8f, pal->text_primary, spd_str);
    draw_label(175.0f, 135.0f, 0.5f, 0.55f, pal->text_secondary, telemetry_get_unit(PID_VEHICLE_SPEED, cfg->units));

    // RPM Sub-reading
    char rpm_str[32];
    snprintf(rpm_str, sizeof(rpm_str), "%.0f RPM", rpm);
    draw_label(150.0f, 155.0f, 0.5f, 0.65f, (rpm >= redline) ? pal->redline_color : pal->text_secondary, rpm_str);

    // 4 Corner Telemetry Data Blocks
    // Top-Left: Coolant
    float ect = telemetry_get_value(PID_COOLANT_TEMP, cfg->units);
    char ect_s[32];
    snprintf(ect_s, sizeof(ect_s), "ECT: %.0f %s", ect, telemetry_get_unit(PID_COOLANT_TEMP, cfg->units));
    draw_label(15.0f, 40.0f, 0.5f, 0.5f, pal->text_primary, ect_s);

    // Bottom-Left: Throttle %
    float tps = telemetry_get_value(PID_THROTTLE_POS, cfg->units);
    char tps_s[32];
    snprintf(tps_s, sizeof(tps_s), "TPS: %.0f %%", tps);
    draw_label(15.0f, 185.0f, 0.5f, 0.5f, pal->text_primary, tps_s);

    // Top-Right: MAP / Boost PSI
    float map = telemetry_get_value(PID_MAP_BOOST, cfg->units);
    char map_s[32];
    snprintf(map_s, sizeof(map_s), "MAP: %.1f %s", map, telemetry_get_unit(PID_MAP_BOOST, cfg->units));
    draw_label(290.0f, 40.0f, 0.5f, 0.5f, pal->text_primary, map_s);

    // Bottom-Right: Battery Voltage
    float volt = telemetry_get_value(PID_BATTERY_VOLTAGE_ELM, cfg->units);
    char volt_s[32];
    snprintf(volt_s, sizeof(volt_s), "BAT: %.1f V", volt);
    draw_label(290.0f, 185.0f, 0.5f, 0.5f, pal->text_primary, volt_s);
}

// Layout 3: Telemetry Diagnostics Grid
static void render_layout_grid(const theme_palette_t* pal, layout_config_t* cfg) {
    float col_w = 95.0f;
    float row_h = 95.0f;

    for (int i = 0; i < 8; i++) {
        float x = 10.0f + (i % 4) * (col_w + 4.0f);
        float y = 18.0f + (i / 4) * (row_h + 8.0f);

        obd_pid_id_t pid = cfg->slot_pids[i];
        const pid_metadata_t* meta = telemetry_get_metadata(pid);
        float val = telemetry_get_value(pid, cfg->units);

        C2D_DrawRectSolid(x, y, 0.2f, col_w, row_h, pal->dial_face);
        C2D_DrawRectSolid(x, y, 0.15f, col_w, 2.0f, pal->cluster_bezel);

        draw_label(x + 6.0f, y + 6.0f, 0.5f, 0.38f, pal->text_secondary, meta->short_name);

        char val_str[16];
        if (val >= 1000.0f) snprintf(val_str, sizeof(val_str), "%.0f", val);
        else snprintf(val_str, sizeof(val_str), "%.1f", val);
        draw_label(x + 6.0f, y + 32.0f, 0.5f, 0.55f, pal->text_primary, val_str);

        draw_label(x + 6.0f, y + 66.0f, 0.5f, 0.35f, pal->text_secondary, telemetry_get_unit(pid, cfg->units));
    }
}

void ui_render_top_screen(gfxScreen_t screen, gfx3dSide_t side) {
    const theme_palette_t* pal = theme_get_palette();
    layout_config_t* cfg = layout_get_current();

    // Clear top background
    C2D_DrawRectSolid(0, 0, 0.0f, 400, 240, pal->bg_color);

    // Read 3DS hardware slider
    float slider = osGet3DSliderState();
    if (!pal->draw_3d_depth) slider = 0.0f;

    switch (cfg->style) {
        case LAYOUT_DUAL_DIAL:
            render_layout_dual_dial(slider, side, pal, cfg);
            break;
        case LAYOUT_QUAD_TILES:
            render_layout_quad_tiles(pal, cfg);
            break;
        case LAYOUT_RACE_SWEEP:
            render_layout_race_sweep(pal, cfg);
            break;
        case LAYOUT_TELEMETRY_GRID:
            render_layout_grid(pal, cfg);
            break;
        default:
            break;
    }
}

// Bottom Screen Touch UI Rendering
void ui_render_bottom_screen(void) {
    // If QR sub-view is active, defer to QR manager
    if (qr_manager_get_state() != QR_VIEW_NONE) {
        qr_manager_render_bottom_screen();
        return;
    }

    const theme_palette_t* pal = theme_get_palette();
    layout_config_t* cfg = layout_get_current();

    // Background
    C2D_DrawRectSolid(0, 0, 0.0f, 320, 240, C2D_Color32(18, 22, 30, 255));

    // Tab Bar across the top (Height: 32px)
    const char* tab_names[TAB_COUNT] = { "GAUGES", "FAULTS", "STYLES", "SHARE" };
    float tab_w = 320.0f / TAB_COUNT;

    for (int i = 0; i < TAB_COUNT; i++) {
        float tx = i * tab_w;
        u32 tab_bg = (i == (int)s_active_tab) ? C2D_Color32(45, 52, 68, 255) : C2D_Color32(25, 30, 40, 255);
        C2D_DrawRectSolid(tx, 0, 0.2f, tab_w - 2.0f, 30.0f, tab_bg);
        u32 text_col = (i == (int)s_active_tab) ? C2D_Color32(255, 255, 255, 255) : C2D_Color32(140, 150, 170, 255);
        draw_label(tx + 12.0f, 8.0f, 0.5f, 0.42f, text_col, tab_names[i]);
    }

    // If currently picking a PID for a slot, show full-screen PID picker
    if (s_editing_slot >= 0) {
        C2D_DrawRectSolid(10, 36, 0.5f, 300, 195, C2D_Color32(25, 30, 42, 255));
        draw_label(20, 42, 0.6f, 0.48f, C2D_Color32(255, 215, 0, 255), "SELECT METRIC FOR GAUGE SLOT:");

        // List 5 PIDs at a time with up/down arrows
        int visible_count = 5;
        for (int i = 0; i < visible_count; i++) {
            int pid_idx = s_pid_scroll_offset + i + 1;
            if (pid_idx < PID_COUNT) {
                const pid_metadata_t* meta = telemetry_get_metadata((obd_pid_id_t)pid_idx);
                float item_y = 66.0f + (i * 26.0f);
                C2D_DrawRectSolid(16, item_y, 0.55f, 288, 24.0f, C2D_Color32(38, 45, 60, 255));
                draw_label(24, item_y + 4.0f, 0.6f, 0.42f, C2D_Color32(255, 255, 255, 255), meta->long_name);
                draw_label(220, item_y + 4.0f, 0.6f, 0.40f, C2D_Color32(0, 220, 255, 255), meta->code_str);
            }
        }

        // Close / Cancel button
        C2D_DrawRectSolid(16, 202, 0.6f, 288, 24.0f, C2D_Color32(180, 40, 40, 255));
        draw_label(130, 206, 0.7f, 0.42f, C2D_Color32(255, 255, 255, 255), "CANCEL");
        return;
    }

    // Active Tab Contents
    switch (s_active_tab) {
        case TAB_GAUGES: {
            // Layout Style Switcher
            C2D_DrawRectSolid(12, 38, 0.2f, 296, 28.0f, C2D_Color32(35, 42, 56, 255));
            char l_str[64];
            snprintf(l_str, sizeof(l_str), "Layout: %s  [TAP TO CHANGE]", layout_get_style_name(cfg->style));
            draw_label(20, 44, 0.5f, 0.42f, C2D_Color32(255, 255, 255, 255), l_str);

            // Unit toggle button
            C2D_DrawRectSolid(12, 72, 0.2f, 144, 28.0f, C2D_Color32(35, 42, 56, 255));
            draw_label(20, 78, 0.5f, 0.42f, C2D_Color32(255, 255, 255, 255),
                       (cfg->units == UNITS_IMPERIAL) ? "Units: IMPERIAL (MPH/F)" : "Units: METRIC (km/h/C)");

            // Connection Mode toggle button
            C2D_DrawRectSolid(164, 72, 0.2f, 144, 28.0f, C2D_Color32(35, 42, 56, 255));
            draw_label(172, 78, 0.5f, 0.40f, C2D_Color32(255, 255, 255, 255),
                       (cfg->conn_mode == CONN_MODE_ELM327_WIFI) ? "Mode: OPTION A (ELM)" : "Mode: OPTION B (ESP)");

            // Gauge Slot Assignment Buttons
            draw_label(14, 108, 0.5f, 0.40f, C2D_Color32(180, 195, 215, 255), "CONFIGURE GAUGE SLOTS (Tap slot to reassign):");
            for (int i = 0; i < 4; i++) {
                float sx = (i % 2 == 0) ? 12.0f : 164.0f;
                float sy = (i < 2) ? 126.0f : 160.0f;
                obd_pid_id_t pid = cfg->slot_pids[i];
                const pid_metadata_t* meta = telemetry_get_metadata(pid);

                C2D_DrawRectSolid(sx, sy, 0.2f, 144.0f, 28.0f, C2D_Color32(40, 48, 64, 255));
                char s_btn[32];
                snprintf(s_btn, sizeof(s_btn), "Slot %d: %s", i + 1, meta->short_name);
                draw_label(sx + 10.0f, sy + 7.0f, 0.5f, 0.42f, C2D_Color32(0, 220, 255, 255), s_btn);
            }

            // Status bar at bottom
            C2D_DrawRectSolid(0, 216, 0.2f, 320, 24, C2D_Color32(10, 14, 20, 255));
            draw_label(10, 220, 0.5f, 0.35f, C2D_Color32(150, 220, 100, 255), g_telemetry.status_message);
            break;
        }

        case TAB_DIAGNOSTICS: {
            draw_label(14, 40, 0.5f, 0.52f, C2D_Color32(255, 255, 255, 255), "VEHICLE DIAGNOSTICS & FAULT CODES");

            // DTC List area
            C2D_DrawRectSolid(12, 60, 0.2f, 296, 95.0f, C2D_Color32(25, 30, 42, 255));
            if (g_telemetry.dtc_count == 0) {
                draw_label(30, 95, 0.5f, 0.48f, C2D_Color32(0, 230, 120, 255), "No Trouble Codes Stored (MIL Off)");
            } else {
                for (int i = 0; i < g_telemetry.dtc_count && i < 4; i++) {
                    draw_label(30, 70.0f + (i * 20.0f), 0.5f, 0.48f, C2D_Color32(255, 60, 60, 255), g_telemetry.dtcs[i]);
                }
            }

            // Action Buttons
            // Scan Button
            C2D_DrawRectSolid(12, 165, 0.2f, 144, 38.0f, C2D_Color32(30, 120, 220, 255));
            draw_label(35, 175, 0.5f, 0.48f, C2D_Color32(255, 255, 255, 255), "SCAN VEHICLE");

            // Clear DTCs Button
            C2D_DrawRectSolid(164, 165, 0.2f, 144, 38.0f, C2D_Color32(200, 40, 40, 255));
            draw_label(180, 175, 0.5f, 0.48f, C2D_Color32(255, 255, 255, 255), "CLEAR CODES / CEL");
            break;
        }

        case TAB_STYLE: {
            draw_label(14, 40, 0.5f, 0.52f, C2D_Color32(255, 255, 255, 255), "DASHBOARD THEMES & VISUALS");

            for (int i = 0; i < THEME_COUNT; i++) {
                float by = 68.0f + (i * 38.0f);
                bool is_active = (theme_get_current() == (dashboard_theme_id_t)i);
                u32 btn_col = is_active ? C2D_Color32(0, 150, 220, 255) : C2D_Color32(35, 42, 56, 255);

                C2D_DrawRectSolid(14, by, 0.2f, 292, 32.0f, btn_col);
                char t_str[64];
                snprintf(t_str, sizeof(t_str), "%s %s", theme_get_name((dashboard_theme_id_t)i), is_active ? "(ACTIVE)" : "");
                draw_label(24, by + 8.0f, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), t_str);
            }

            draw_label(14, 195, 0.5f, 0.38f, C2D_Color32(180, 190, 205, 255),
                       "* Stereoscopic 3D depth can be adjusted with the 3D slider.");
            break;
        }

        case TAB_SHARE_QR: {
            draw_label(14, 40, 0.5f, 0.52f, C2D_Color32(255, 255, 255, 255), "LAYOUT SHARING & QR SYSTEM");

            // Generate QR Code Button
            C2D_DrawRectSolid(14, 68, 0.2f, 292, 36.0f, C2D_Color32(0, 140, 200, 255));
            draw_label(45, 78, 0.5f, 0.48f, C2D_Color32(255, 255, 255, 255), "GENERATE LAYOUT QR CODE");

            // Scan QR Code via Camera Button
            C2D_DrawRectSolid(14, 114, 0.2f, 292, 36.0f, C2D_Color32(60, 160, 80, 255));
            draw_label(45, 124, 0.5f, 0.48f, C2D_Color32(255, 255, 255, 255), "SCAN QR WITH 3DS CAMERA");

            // Save Config to SD Card Button
            C2D_DrawRectSolid(14, 160, 0.2f, 292, 36.0f, C2D_Color32(45, 52, 68, 255));
            draw_label(60, 170, 0.5f, 0.48f, C2D_Color32(255, 255, 255, 255), "SAVE LAYOUT TO SD CARD");
            break;
        }

        default:
            break;
    }
}

// Touch Handling Logic
void ui_handle_touch(touchPosition touch, u32 kDown) {
    if (!(kDown & KEY_TOUCH)) return;

    // Check if QR viewer is open
    if (qr_manager_get_state() != QR_VIEW_NONE) {
        qr_manager_close();
        return;
    }

    // Check if in PID editing popup
    if (s_editing_slot >= 0) {
        // Cancel button
        if (touch.py >= 200 && touch.py <= 230) {
            s_editing_slot = -1;
            return;
        }
        // Slot items
        for (int i = 0; i < 5; i++) {
            float item_y = 66.0f + (i * 26.0f);
            if (touch.py >= item_y && touch.py <= item_y + 24.0f) {
                int pid_idx = s_pid_scroll_offset + i + 1;
                if (pid_idx < PID_COUNT) {
                    layout_set_slot_pid(s_editing_slot, (obd_pid_id_t)pid_idx);
                    s_editing_slot = -1;
                    layout_save_to_sd();
                    return;
                }
            }
        }
        return;
    }

    // Top Tab Bar Navigation (Y: 0 to 32)
    if (touch.py < 32) {
        float tab_w = 320.0f / TAB_COUNT;
        int selected = (int)(touch.px / tab_w);
        if (selected >= 0 && selected < TAB_COUNT) {
            s_active_tab = (bottom_tab_t)selected;
        }
        return;
    }

    layout_config_t* cfg = layout_get_current();

    // Tab-specific touch targets
    switch (s_active_tab) {
        case TAB_GAUGES:
            // Cycle layout
            if (touch.py >= 38 && touch.py <= 66) {
                layout_cycle_style();
                layout_save_to_sd();
            }
            // Toggle Units (Imperial / Metric)
            else if (touch.py >= 72 && touch.py <= 100 && touch.px < 160) {
                cfg->units = (cfg->units == UNITS_IMPERIAL) ? UNITS_METRIC : UNITS_IMPERIAL;
                layout_save_to_sd();
            }
            // Toggle Connection Mode (Option A / Option B)
            else if (touch.py >= 72 && touch.py <= 100 && touch.px >= 160) {
                cfg->conn_mode = (cfg->conn_mode == CONN_MODE_ELM327_WIFI) ? CONN_MODE_ESP32_BRIDGE : CONN_MODE_ELM327_WIFI;
                telemetry_set_mode(cfg->conn_mode, cfg->target_ip, cfg->target_port);
                layout_save_to_sd();
            }
            // Slot picking
            else if (touch.py >= 126 && touch.py <= 154) {
                s_editing_slot = (touch.px < 160) ? 0 : 1;
            } else if (touch.py >= 160 && touch.py <= 188) {
                s_editing_slot = (touch.px < 160) ? 2 : 3;
            }
            break;

        case TAB_DIAGNOSTICS:
            // Scan Vehicle
            if (touch.py >= 165 && touch.py <= 205 && touch.px < 160) {
                telemetry_request_dtcs();
            }
            // Clear Codes
            else if (touch.py >= 165 && touch.py <= 205 && touch.px >= 160) {
                telemetry_clear_dtcs();
            }
            break;

        case TAB_STYLE:
            for (int i = 0; i < THEME_COUNT; i++) {
                float by = 68.0f + (i * 38.0f);
                if (touch.py >= by && touch.py <= by + 32.0f) {
                    theme_set((dashboard_theme_id_t)i);
                    cfg->theme = (dashboard_theme_id_t)i;
                    layout_save_to_sd();
                    break;
                }
            }
            break;

        case TAB_SHARE_QR:
            // Generate QR
            if (touch.py >= 68 && touch.py <= 104) {
                qr_manager_show_current_layout();
            }
            // Scan QR
            else if (touch.py >= 114 && touch.py <= 150) {
                qr_manager_start_scanner();
            }
            // Save to SD
            else if (touch.py >= 160 && touch.py <= 196) {
                layout_save_to_sd();
            }
            break;

        default:
            break;
    }
}

// Physical Button Hotkeys
void ui_handle_keys(u32 kDown) {
    if (kDown & KEY_B) {
        if (qr_manager_get_state() != QR_VIEW_NONE) {
            qr_manager_close();
        } else if (s_editing_slot >= 0) {
            s_editing_slot = -1;
        }
    }
    // Quick theme toggle with X button
    if (kDown & KEY_X) {
        theme_cycle_next();
        layout_get_current()->theme = theme_get_current();
        layout_save_to_sd();
    }
    // Quick layout cycle with Y button
    if (kDown & KEY_Y) {
        layout_cycle_style();
        layout_save_to_sd();
    }
    // Scroll PIDs in picker with D-pad Up/Down
    if (s_editing_slot >= 0) {
        if ((kDown & KEY_DUP) && s_pid_scroll_offset > 0) {
            s_pid_scroll_offset--;
        }
        if ((kDown & KEY_DDOWN) && s_pid_scroll_offset < PID_COUNT - 6) {
            s_pid_scroll_offset++;
        }
    }
}
