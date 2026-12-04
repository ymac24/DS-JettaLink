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
// Layout 0: Dual Dials (VW Mk6 MFA Style with Scaling)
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

static void render_layout_dual_dial(float slider, gfx3dSide_t side, const theme_palette_t* pal, layout_config_t* cfg) {
    float parallax = (side == GFX_LEFT ? -1.0f : 1.0f) * slider * 4.0f;
    float scale = cfg->gauge_scale;

    // Slot 0: Left Dial (RPM)
    obd_pid_id_t pid_l = cfg->slot_pids[0];
    const pid_metadata_t* meta_l = telemetry_get_metadata(pid_l);
    float val_l = telemetry_get_value(pid_l, cfg->units);
    draw_circular_gauge(100.0f, 120.0f, 85.0f, val_l, meta_l->min_val, meta_l->max_val,
                        meta_l->warn_val, meta_l->redline_val, meta_l->short_name,
                        telemetry_get_unit(pid_l, cfg->units), parallax, pal, scale);

    // Slot 1: Right Dial (Speed)
    obd_pid_id_t pid_r = cfg->slot_pids[1];
    const pid_metadata_t* meta_r = telemetry_get_metadata(pid_r);
    float val_r = telemetry_get_value(pid_r, cfg->units);
    draw_circular_gauge(300.0f, 120.0f, 85.0f, val_r, meta_r->min_val, meta_r->max_val,
                        meta_r->warn_val, meta_r->redline_val, meta_r->short_name,
                        telemetry_get_unit(pid_r, cfg->units), parallax, pal, scale);

    // Center MFA Screen
    float mfa_x = 195.0f;
    C2D_DrawRectSolid(mfa_x - 30.0f, 45.0f, 0.2f, 70.0f, 150.0f, pal->mfa_screen_bg);
    C2D_DrawRectSolid(mfa_x - 32.0f, 43.0f, 0.18f, 74.0f, 154.0f, pal->cluster_bezel);

    // Gear Indicator on MFA
    vag_gear_t gear = (vag_gear_t)(int)g_telemetry.values[PID_CURRENT_GEAR];
    draw_label(mfa_x - 12.0f, 52.0f, 0.5f, 0.85f, pal->needle_color, telemetry_get_gear_string(gear));

    // Coolant Temp on MFA
    obd_pid_id_t pid_c1 = cfg->slot_pids[2];
    const pid_metadata_t* meta_c1 = telemetry_get_metadata(pid_c1);
    float val_c1 = telemetry_get_value(pid_c1, cfg->units);
    char buf1[32];
    snprintf(buf1, sizeof(buf1), "%.0f%s", val_c1, telemetry_get_unit(pid_c1, cfg->units));
    draw_label(mfa_x - 24.0f, 95.0f, 0.5f, 0.40f, pal->text_secondary, meta_c1->short_name);
    draw_label(mfa_x - 24.0f, 110.0f, 0.5f, 0.50f, pal->mfa_screen_text, buf1);

    // Voltage on MFA
    obd_pid_id_t pid_c2 = cfg->slot_pids[3];
    const pid_metadata_t* meta_c2 = telemetry_get_metadata(pid_c2);
    float val_c2 = telemetry_get_value(pid_c2, cfg->units);
    char buf2[32];
    snprintf(buf2, sizeof(buf2), "%.1fV", val_c2);
    draw_label(mfa_x - 24.0f, 135.0f, 0.5f, 0.40f, pal->text_secondary, meta_c2->short_name);
    draw_label(mfa_x - 24.0f, 150.0f, 0.5f, 0.50f, pal->mfa_screen_text, buf2);

    // Check Engine Light
    if (g_telemetry.cel_active || g_telemetry.dtc_count > 0) {
        C2D_DrawRectSolid(mfa_x - 18.0f, 172.0f, 0.5f, 45.0f, 18.0f, C2D_Color32(255, 140, 0, 220));
        draw_label(mfa_x - 14.0f, 174.0f, 0.6f, 0.38f, C2D_Color32(0, 0, 0, 255), "CHECK");
    }
}

// -------------------------------------------------------------
// Layout 1: Quad Digital Tiles (Scaled)
// -------------------------------------------------------------
static void render_layout_quad_tiles(const theme_palette_t* pal, layout_config_t* cfg) {
    float scale = cfg->tile_scale;
    float tile_w = 180.0f * scale;
    float tile_h = 100.0f * scale;

    for (int i = 0; i < 4; i++) {
        float tx = (i % 2 == 0) ? (200.0f - tile_w - 6.0f) : 206.0f;
        float ty = (i < 2) ? (120.0f - tile_h - 6.0f) : 126.0f;

        obd_pid_id_t pid = cfg->slot_pids[i];
        const pid_metadata_t* meta = telemetry_get_metadata(pid);
        float val = telemetry_get_value(pid, cfg->units);

        C2D_DrawRectSolid(tx, ty, 0.2f, tile_w, tile_h, pal->dial_face);
        C2D_DrawRectSolid(tx, ty, 0.15f, tile_w, 2.0f, pal->cluster_bezel);

        draw_label(tx + 8.0f, ty + 6.0f, 0.5f, 0.42f, pal->text_secondary, meta->long_name);
        draw_label(tx + tile_w - 50.0f, ty + (35.0f * scale), 0.5f, 0.40f, pal->text_secondary, telemetry_get_unit(pid, cfg->units));

        char val_str[32];
        if (val >= 1000.0f) snprintf(val_str, sizeof(val_str), "%.0f", val);
        else snprintf(val_str, sizeof(val_str), "%.1f", val);
        draw_label(tx + 8.0f, ty + (25.0f * scale), 0.5f, 0.85f * scale, pal->text_primary, val_str);

        float frac = (val - meta->min_val) / (meta->max_val - meta->min_val);
        if (frac < 0.0f) frac = 0.0f;
        if (frac > 1.0f) frac = 1.0f;

        float bar_w = tile_w - 16.0f;
        C2D_DrawRectSolid(tx + 8.0f, ty + tile_h - 14.0f, 0.3f, bar_w, 6.0f * scale, pal->dial_tick_minor);
        u32 bar_col = (val >= meta->redline_val) ? pal->redline_color :
                      ((val >= meta->warn_val) ? pal->warn_color : pal->needle_color);
        C2D_DrawRectSolid(tx + 8.0f, ty + tile_h - 14.0f, 0.4f, bar_w * frac, 6.0f * scale, bar_col);
    }
}

// -------------------------------------------------------------
// Layout 2: Race Shift Light Cluster (Scaled)
// -------------------------------------------------------------
static void render_layout_race_sweep(const theme_palette_t* pal, layout_config_t* cfg) {
    float rpm = telemetry_get_value(PID_ENGINE_RPM, cfg->units);
    float redline = 6200.0f;

    int leds = 10;
    float s_scale = cfg->shift_bar_scale;
    float led_w = 34.0f * s_scale;
    float led_h = 14.0f * s_scale;
    float led_gap = 4.0f * s_scale;
    float total_w = (leds * led_w) + ((leds - 1) * led_gap);
    float start_x = (400.0f - total_w) / 2.0f;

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

        C2D_DrawRectSolid(start_x + (i * (led_w + led_gap)), 10.0f, 0.4f, led_w, led_h, col);
    }

    float spd = telemetry_get_value(PID_VEHICLE_SPEED, cfg->units);
    char spd_str[16];
    snprintf(spd_str, sizeof(spd_str), "%.0f", spd);
    draw_label(155.0f, 45.0f, 0.5f, 1.8f, pal->text_primary, spd_str);
    draw_label(175.0f, 130.0f, 0.5f, 0.55f, pal->text_secondary, telemetry_get_unit(PID_VEHICLE_SPEED, cfg->units));

    vag_gear_t gear = (vag_gear_t)(int)g_telemetry.values[PID_CURRENT_GEAR];
    draw_label(75.0f, 80.0f, 0.5f, 1.4f, pal->needle_color, telemetry_get_gear_string(gear));

    char rpm_str[32];
    snprintf(rpm_str, sizeof(rpm_str), "%.0f RPM", rpm);
    draw_label(150.0f, 150.0f, 0.5f, 0.65f, (rpm >= redline) ? pal->redline_color : pal->text_secondary, rpm_str);

    // Corner Telemetry
    float ect = telemetry_get_value(PID_COOLANT_TEMP, cfg->units);
    char ect_s[32];
    snprintf(ect_s, sizeof(ect_s), "ECT: %.0f%s", ect, telemetry_get_unit(PID_COOLANT_TEMP, cfg->units));
    draw_label(15.0f, 185.0f, 0.5f, 0.45f, pal->text_primary, ect_s);

    float volt = telemetry_get_value(PID_BATTERY_VOLTAGE_ELM, cfg->units);
    char volt_s[32];
    snprintf(volt_s, sizeof(volt_s), "BAT: %.1fV", volt);
    draw_label(295.0f, 185.0f, 0.5f, 0.45f, pal->text_primary, volt_s);
}

// -------------------------------------------------------------
// Layout 3: Telemetry Grid
// -------------------------------------------------------------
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

// -------------------------------------------------------------
// Layout 4: Interactive 3D Jetta Wireframe Model
// -------------------------------------------------------------
static void render_layout_3d_car(float slider, gfx3dSide_t side, const theme_palette_t* pal, layout_config_t* cfg) {
    float parallax = (side == GFX_LEFT ? -1.0f : 1.0f) * slider * 6.0f;
    float m_scale = cfg->model_3d_scale;

    float cx = 200.0f + parallax;
    float cy = 120.0f;

    u32 wire_col = pal->dial_tick_major;
    u32 accent_col = pal->needle_color;

    // Body Chassis Frame (3D isometric perspective)
    // Cabin roof
    C2D_DrawLine(cx - 35.0f * m_scale, cy - 35.0f * m_scale, wire_col, cx + 25.0f * m_scale, cy - 35.0f * m_scale, wire_col, 2.0f, 0.3f);
    // Windshield
    C2D_DrawLine(cx - 35.0f * m_scale, cy - 35.0f * m_scale, wire_col, cx - 65.0f * m_scale, cy - 5.0f * m_scale, wire_col, 2.0f, 0.3f);
    // Rear window
    C2D_DrawLine(cx + 25.0f * m_scale, cy - 35.0f * m_scale, wire_col, cx + 55.0f * m_scale, cy - 5.0f * m_scale, wire_col, 2.0f, 0.3f);
    // Hood & Trunk
    C2D_DrawLine(cx - 65.0f * m_scale, cy - 5.0f * m_scale, wire_col, cx - 110.0f * m_scale, cy - 2.0f * m_scale, wire_col, 2.0f, 0.3f);
    C2D_DrawLine(cx + 55.0f * m_scale, cy - 5.0f * m_scale, wire_col, cx + 100.0f * m_scale, cy - 2.0f * m_scale, wire_col, 2.0f, 0.3f);
    // Front and Rear Bumpers
    C2D_DrawLine(cx - 110.0f * m_scale, cy - 2.0f * m_scale, wire_col, cx - 110.0f * m_scale, cy + 25.0f * m_scale, wire_col, 2.0f, 0.3f);
    C2D_DrawLine(cx + 100.0f * m_scale, cy - 2.0f * m_scale, wire_col, cx + 100.0f * m_scale, cy + 25.0f * m_scale, wire_col, 2.0f, 0.3f);
    // Bottom rocker panel
    C2D_DrawLine(cx - 110.0f * m_scale, cy + 25.0f * m_scale, wire_col, cx + 100.0f * m_scale, cy + 25.0f * m_scale, wire_col, 2.0f, 0.3f);

    // Front Wheels (Steering Angle rotation)
    float steer_deg = g_telemetry.values[PID_STEERING_ANGLE];
    float steer_rad = (steer_deg / 15.0f) * DEG2RAD; // Rack angle
    float w_rad = 18.0f * m_scale;
    float fw_x = cx - 75.0f * m_scale;
    float fw_y = cy + 26.0f * m_scale;

    float wx1 = fw_x - cosf(steer_rad) * w_rad;
    float wy1 = fw_y - sinf(steer_rad) * (w_rad * 0.4f);
    float wx2 = fw_x + cosf(steer_rad) * w_rad;
    float wy2 = fw_y + sinf(steer_rad) * (w_rad * 0.4f);
    C2D_DrawLine(wx1, wy1, accent_col, wx2, wy2, accent_col, 4.0f * m_scale, 0.4f);
    C2D_DrawCircleSolid(fw_x, fw_y, 0.35f, 10.0f * m_scale, pal->cluster_bezel);

    // Rear Wheel
    float rw_x = cx + 65.0f * m_scale;
    float rw_y = cy + 26.0f * m_scale;
    C2D_DrawLine(rw_x - w_rad, rw_y, wire_col, rw_x + w_rad, rw_y, wire_col, 4.0f * m_scale, 0.4f);
    C2D_DrawCircleSolid(rw_x, rw_y, 0.35f, 10.0f * m_scale, pal->cluster_bezel);

    // Interactive Real Door Opening (Driver Door Swing)
    int doors = (int)g_telemetry.values[PID_DOOR_STATUS_MASK];
    if (doors & DOOR_DRIVER_MASK) {
        // Door swung open
        C2D_DrawLine(cx - 30.0f * m_scale, cy - 20.0f * m_scale, pal->warn_color,
                     cx - 15.0f * m_scale, cy + 15.0f * m_scale, pal->warn_color, 3.0f, 0.5f);
        draw_label(cx - 35.0f, cy + 45.0f, 0.5f, 0.42f, pal->warn_color, "DOOR OPEN");
    }

    // Headlight Beams
    int lights = (int)g_telemetry.values[PID_LIGHTS_MASK];
    if (lights & (LIGHT_LOW_BEAM_MASK | LIGHT_HIGH_BEAM_MASK)) {
        u32 beam_col = C2D_Color32(255, 255, 180, 80);
        C2D_DrawTriangle(cx - 110.0f * m_scale, cy + 5.0f * m_scale, beam_col,
                         cx - 180.0f * m_scale, cy - 25.0f * m_scale, beam_col,
                         cx - 180.0f * m_scale, cy + 40.0f * m_scale, beam_col, 0.25f);
    }

    // Live Readouts
    char str_steer[32];
    snprintf(str_steer, sizeof(str_steer), "STEER: %.1f°", steer_deg);
    draw_label(20.0f, 20.0f, 0.5f, 0.48f, pal->text_primary, str_steer);

    float spd = telemetry_get_value(PID_VEHICLE_SPEED, cfg->units);
    char str_spd[32];
    snprintf(str_spd, sizeof(str_spd), "SPEED: %.0f %s", spd, telemetry_get_unit(PID_VEHICLE_SPEED, cfg->units));
    draw_label(280.0f, 20.0f, 0.5f, 0.48f, pal->text_primary, str_spd);
}

// -------------------------------------------------------------
// Layout 5: Dynamics, G-Radar & 4-Wheel Slip
// -------------------------------------------------------------
static void render_layout_dynamics(const theme_palette_t* pal, layout_config_t* cfg) {
    float cx = 110.0f;
    float cy = 120.0f;
    float r = 70.0f;

    // Friction Circle G-Meter
    C2D_DrawCircleSolid(cx, cy, 0.15f, r, pal->dial_face);
    C2D_DrawCircleSolid(cx, cy, 0.16f, r * 0.5f, pal->cluster_bezel);
    C2D_DrawLine(cx - r, cy, pal->dial_tick_minor, cx + r, cy, pal->dial_tick_minor, 1.0f, 0.2f);
    C2D_DrawLine(cx, cy - r, pal->dial_tick_minor, cx, cy + r, pal->dial_tick_minor, 1.0f, 0.2f);

    draw_label(cx - 10.0f, cy - r + 4.0f, 0.5f, 0.35f, pal->text_secondary, "1.0G");
    draw_label(cx - 10.0f, cy - (r * 0.5f) + 4.0f, 0.5f, 0.35f, pal->text_secondary, "0.5G");

    // Trailing G-history dots
    for (int i = 0; i < G_TRAIL_LENGTH; i++) {
        float gx = g_telemetry.g_trail_x[i];
        float gy = g_telemetry.g_trail_y[i];
        float tx = cx + (gx * r);
        float ty = cy - (gy * r);
        C2D_DrawCircleSolid(tx, ty, 0.3f, 2.0f, pal->dial_tick_minor);
    }

    // Active G-force point
    float lat_g = g_telemetry.values[PID_G_FORCE_LAT];
    float lon_g = g_telemetry.values[PID_G_FORCE_LON];
    float px = cx + (lat_g * r);
    float py = cy - (lon_g * r);
    C2D_DrawCircleSolid(px, py, 0.45f, 6.0f, pal->needle_color);

    char g_str[32];
    snprintf(g_str, sizeof(g_str), "LAT: %+.2fG | LON: %+.2fG", lat_g, lon_g);
    draw_label(20.0f, 205.0f, 0.5f, 0.42f, pal->text_primary, g_str);

    // 4-Wheel Speed & Slip Radar
    float wx = 290.0f;
    float wy = 110.0f;
    C2D_DrawRectSolid(wx - 25.0f, wy - 55.0f, 0.2f, 50.0f, 110.0f, pal->dial_face); // Vehicle silhouette

    float s_fl = telemetry_get_value(PID_WHEEL_SPEED_FL, cfg->units);
    float s_fr = telemetry_get_value(PID_WHEEL_SPEED_FR, cfg->units);
    float s_rl = telemetry_get_value(PID_WHEEL_SPEED_RL, cfg->units);
    float s_rr = telemetry_get_value(PID_WHEEL_SPEED_RR, cfg->units);

    char b_fl[16], b_fr[16], b_rl[16], b_rr[16];
    snprintf(b_fl, sizeof(b_fl), "FL:%.1f", s_fl);
    snprintf(b_fr, sizeof(b_fr), "FR:%.1f", s_fr);
    snprintf(b_rl, sizeof(b_rl), "RL:%.1f", s_rl);
    snprintf(b_rr, sizeof(b_rr), "RR:%.1f", s_rr);

    draw_label(wx - 75.0f, wy - 50.0f, 0.5f, 0.40f, pal->text_primary, b_fl);
    draw_label(wx + 30.0f, wy - 50.0f, 0.5f, 0.40f, pal->text_primary, b_fr);
    draw_label(wx - 75.0f, wy + 40.0f, 0.5f, 0.40f, pal->text_primary, b_rl);
    draw_label(wx + 30.0f, wy + 40.0f, 0.5f, 0.40f, pal->text_primary, b_rr);

    // Brake Pressure Bar
    float brk = telemetry_get_value(PID_BRAKE_PRESSURE, cfg->units);
    char brk_str[32];
    snprintf(brk_str, sizeof(brk_str), "BRAKE: %.0f %s", brk, telemetry_get_unit(PID_BRAKE_PRESSURE, cfg->units));
    draw_label(220.0f, 185.0f, 0.5f, 0.45f, pal->warn_color, brk_str);
}

// -------------------------------------------------------------
// Layout 6: 07K 5-Cylinder Combustion Health Pentagram
// -------------------------------------------------------------
static void render_layout_5cyl_pentagram(const theme_palette_t* pal, layout_config_t* cfg) {
    float cx = 200.0f;
    float cy = 115.0f;
    float r = 75.0f;

    // 5 Pentagon Vertices
    float angles[5] = { -90.0f, -18.0f, 54.0f, 126.0f, 198.0f };

    // Outer Reference Pentagon
    for (int i = 0; i < 5; i++) {
        int next = (i + 1) % 5;
        float x1 = cx + cosf(angles[i] * DEG2RAD) * r;
        float y1 = cy + sinf(angles[i] * DEG2RAD) * r;
        float x2 = cx + cosf(angles[next] * DEG2RAD) * r;
        float y2 = cy + sinf(angles[next] * DEG2RAD) * r;
        C2D_DrawLine(x1, y1, pal->dial_tick_minor, x2, y2, pal->dial_tick_minor, 1.5f, 0.2f);
        C2D_DrawLine(cx, cy, pal->dial_tick_minor, x1, y1, pal->dial_tick_minor, 1.0f, 0.15f);

        // Cylinder Label & Knock
        float knk = g_telemetry.values[PID_CYL1_KNOCK + i];
        int mis = (int)g_telemetry.values[PID_CYL1_MISFIRE + i];
        char c_buf[32];
        snprintf(c_buf, sizeof(c_buf), "C%d: -%.1f° [M:%d]", i + 1, knk, mis);

        float lx = cx + cosf(angles[i] * DEG2RAD) * (r + 18.0f) - 30.0f;
        float ly = cy + sinf(angles[i] * DEG2RAD) * (r + 14.0f) - 6.0f;
        draw_label(lx, ly, 0.5f, 0.38f, (knk > 3.0f) ? pal->warn_color : pal->text_primary, c_buf);
    }

    // Engine Torque & AFR Center Readouts
    float trq = telemetry_get_value(PID_CALCULATED_TORQUE, cfg->units);
    float afr = g_telemetry.values[PID_LAMBDA_AFR];
    char t_str[32], a_str[32];
    snprintf(t_str, sizeof(t_str), "%.0f %s", trq, telemetry_get_unit(PID_CALCULATED_TORQUE, cfg->units));
    snprintf(a_str, sizeof(a_str), "AFR: %.2f", afr);

    draw_label(cx - 30.0f, cy - 14.0f, 0.5f, 0.55f, pal->text_primary, t_str);
    draw_label(cx - 25.0f, cy + 6.0f, 0.5f, 0.42f, pal->text_secondary, a_str);
}

// -------------------------------------------------------------
// Layout 7: Aisin 09G Automatic Transmission HUD
// -------------------------------------------------------------
static void render_layout_transmission(const theme_palette_t* pal, layout_config_t* cfg) {
    vag_gear_t gear = (vag_gear_t)(int)g_telemetry.values[PID_CURRENT_GEAR];
    vag_gear_t tgear = (vag_gear_t)(int)g_telemetry.values[PID_TARGET_GEAR];

    // Giant Current Gear Box
    C2D_DrawRectSolid(140.0f, 30.0f, 0.2f, 120.0f, 120.0f, pal->dial_face);
    C2D_DrawRectSolid(140.0f, 30.0f, 0.15f, 120.0f, 3.0f, pal->cluster_bezel);

    draw_label(175.0f, 40.0f, 0.5f, 2.2f, pal->needle_color, telemetry_get_gear_string(gear));
    char tg_str[32];
    snprintf(tg_str, sizeof(tg_str), "TARGET: %s", telemetry_get_gear_string(tgear));
    draw_label(160.0f, 125.0f, 0.5f, 0.45f, pal->text_secondary, tg_str);

    // ATF Temperature Dial (Left)
    float atf = telemetry_get_value(PID_ATF_TEMP, cfg->units);
    draw_circular_gauge(70.0f, 110.0f, 55.0f, atf, 0, 260, 215, 235, "ATF",
                        telemetry_get_unit(PID_ATF_TEMP, cfg->units), 0, pal, 1.0f);

    // TCC Lockup State & Slip RPM (Right)
    tcc_lockup_state_t tcc = (tcc_lockup_state_t)(int)g_telemetry.values[PID_TCC_LOCKUP_STATE];
    float slip = g_telemetry.values[PID_TCC_SLIP_RPM];

    C2D_DrawRectSolid(280.0f, 50.0f, 0.2f, 105.0f, 80.0f, pal->dial_face);
    draw_label(290.0f, 58.0f, 0.5f, 0.42f, pal->text_secondary, "TCC CLUTCH");

    const char* tcc_name = (tcc == TCC_LOCKED) ? "LOCKED" : ((tcc == TCC_SLIPPING) ? "SLIP" : "OPEN");
    u32 tcc_col = (tcc == TCC_LOCKED) ? C2D_Color32(0, 230, 100, 255) :
                  ((tcc == TCC_SLIPPING) ? pal->warn_color : pal->text_secondary);
    draw_label(295.0f, 76.0f, 0.5f, 0.65f, tcc_col, tcc_name);

    char slip_str[32];
    snprintf(slip_str, sizeof(slip_str), "Slip: %.0f RPM", slip);
    draw_label(290.0f, 106.0f, 0.5f, 0.40f, pal->text_primary, slip_str);
}

// -------------------------------------------------------------
// Top Screen Master Dispatcher
// -------------------------------------------------------------
void ui_render_top_screen(gfxScreen_t screen, gfx3dSide_t side) {
    const theme_palette_t* pal = theme_get_palette();
    layout_config_t* cfg = layout_get_current();

    C2D_DrawRectSolid(0, 0, 0.0f, 400, 240, pal->bg_color);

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
        case LAYOUT_3D_CAR_MODEL:
            render_layout_3d_car(slider, side, pal, cfg);
            break;
        case LAYOUT_DYNAMICS_RADAR:
            render_layout_dynamics(pal, cfg);
            break;
        case LAYOUT_5CYL_PENTAGRAM:
            render_layout_5cyl_pentagram(pal, cfg);
            break;
        case LAYOUT_TRANSMISSION_HUD:
            render_layout_transmission(pal, cfg);
            break;
        default:
            break;
    }
}

// -------------------------------------------------------------
// Bottom Screen Touch UI & Scaling Controls
// -------------------------------------------------------------
void ui_render_bottom_screen(void) {
    if (qr_manager_get_state() != QR_VIEW_NONE) {
        qr_manager_render_bottom_screen();
        return;
    }

    const theme_palette_t* pal = theme_get_palette();
    layout_config_t* cfg = layout_get_current();

    C2D_DrawRectSolid(0, 0, 0.0f, 320, 240, C2D_Color32(18, 22, 30, 255));

    // Tab Bar (5 Tabs)
    const char* tab_names[TAB_COUNT] = { "GAUGES", "DYNAMICS", "SCALE", "STYLES", "SHARE" };
    float tab_w = 320.0f / TAB_COUNT;

    for (int i = 0; i < TAB_COUNT; i++) {
        float tx = i * tab_w;
        u32 tab_bg = (i == (int)s_active_tab) ? C2D_Color32(45, 52, 68, 255) : C2D_Color32(25, 30, 40, 255);
        C2D_DrawRectSolid(tx, 0, 0.2f, tab_w - 2.0f, 30.0f, tab_bg);
        u32 text_col = (i == (int)s_active_tab) ? C2D_Color32(255, 255, 255, 255) : C2D_Color32(140, 150, 170, 255);
        draw_label(tx + 6.0f, 8.0f, 0.5f, 0.36f, text_col, tab_names[i]);
    }

    // PID Picker Popup
    if (s_editing_slot >= 0) {
        C2D_DrawRectSolid(10, 36, 0.5f, 300, 195, C2D_Color32(25, 30, 42, 255));
        draw_label(20, 42, 0.6f, 0.45f, C2D_Color32(255, 215, 0, 255), "ASSIGN METRIC TO GAUGE SLOT:");

        int visible_count = 5;
        for (int i = 0; i < visible_count; i++) {
            int pid_idx = s_pid_scroll_offset + i + 1;
            if (pid_idx < PID_COUNT) {
                const pid_metadata_t* meta = telemetry_get_metadata((obd_pid_id_t)pid_idx);
                float item_y = 66.0f + (i * 26.0f);
                C2D_DrawRectSolid(16, item_y, 0.55f, 288, 24.0f, C2D_Color32(38, 45, 60, 255));
                draw_label(24, item_y + 4.0f, 0.6f, 0.40f, C2D_Color32(255, 255, 255, 255), meta->long_name);
                draw_label(210, item_y + 4.0f, 0.6f, 0.38f, C2D_Color32(0, 220, 255, 255), meta->short_name);
            }
        }
        C2D_DrawRectSolid(16, 202, 0.6f, 288, 24.0f, C2D_Color32(180, 40, 40, 255));
        draw_label(130, 206, 0.7f, 0.42f, C2D_Color32(255, 255, 255, 255), "CANCEL");
        return;
    }

    switch (s_active_tab) {
        case TAB_GAUGES: {
            C2D_DrawRectSolid(12, 38, 0.2f, 296, 28.0f, C2D_Color32(35, 42, 56, 255));
            char l_str[64];
            snprintf(l_str, sizeof(l_str), "Layout: %s  [TAP TO CYCLE]", layout_get_style_name(cfg->style));
            draw_label(20, 44, 0.5f, 0.40f, C2D_Color32(255, 255, 255, 255), l_str);

            C2D_DrawRectSolid(12, 72, 0.2f, 144, 28.0f, C2D_Color32(35, 42, 56, 255));
            draw_label(20, 78, 0.5f, 0.40f, C2D_Color32(255, 255, 255, 255),
                       (cfg->units == UNITS_IMPERIAL) ? "Units: IMPERIAL" : "Units: METRIC");

            C2D_DrawRectSolid(164, 72, 0.2f, 144, 28.0f, C2D_Color32(35, 42, 56, 255));
            draw_label(172, 78, 0.5f, 0.40f, C2D_Color32(0, 230, 100, 255), "Mode: OPTION B (ESP32)");

            draw_label(14, 108, 0.5f, 0.38f, C2D_Color32(180, 195, 215, 255), "CONFIGURABLE SLOTS (Tap to assign):");
            for (int i = 0; i < 4; i++) {
                float sx = (i % 2 == 0) ? 12.0f : 164.0f;
                float sy = (i < 2) ? 126.0f : 160.0f;
                obd_pid_id_t pid = cfg->slot_pids[i];
                const pid_metadata_t* meta = telemetry_get_metadata(pid);

                C2D_DrawRectSolid(sx, sy, 0.2f, 144.0f, 28.0f, C2D_Color32(40, 48, 64, 255));
                char s_btn[32];
                snprintf(s_btn, sizeof(s_btn), "Slot %d: %s", i + 1, meta->short_name);
                draw_label(sx + 10.0f, sy + 7.0f, 0.5f, 0.40f, C2D_Color32(0, 220, 255, 255), s_btn);
            }

            C2D_DrawRectSolid(0, 216, 0.2f, 320, 24, C2D_Color32(10, 14, 20, 255));
            draw_label(10, 220, 0.5f, 0.35f, C2D_Color32(150, 220, 100, 255), g_telemetry.status_message);
            break;
        }

        case TAB_DYNAMICS: {
            draw_label(14, 38, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "QUICK TELEMETRY HUD SHORTCUTS");

            C2D_DrawRectSolid(14, 60, 0.2f, 292, 32.0f, C2D_Color32(35, 45, 65, 255));
            draw_label(30, 68, 0.5f, 0.42f, C2D_Color32(255, 255, 255, 255), "OPEN 3D INTERACTIVE JETTA");

            C2D_DrawRectSolid(14, 98, 0.2f, 292, 32.0f, C2D_Color32(35, 45, 65, 255));
            draw_label(30, 106, 0.5f, 0.42f, C2D_Color32(255, 255, 255, 255), "OPEN G-RADAR & 4-WHEEL SLIP");

            C2D_DrawRectSolid(14, 136, 0.2f, 292, 32.0f, C2D_Color32(35, 45, 65, 255));
            draw_label(30, 144, 0.5f, 0.42f, C2D_Color32(255, 255, 255, 255), "OPEN 07K 5-CYL PENTAGRAM");

            C2D_DrawRectSolid(14, 174, 0.2f, 292, 32.0f, C2D_Color32(35, 45, 65, 255));
            draw_label(30, 182, 0.5f, 0.42f, C2D_Color32(255, 255, 255, 255), "OPEN 09G TRANSMISSION HUD");
            break;
        }

        // Scaling & Size Controls Tab (User Requested Feature)
        case TAB_SCALE: {
            draw_label(14, 38, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "GRAPHIC SIZING & SCALING OPTIONS");

            // Row 1: Gauge Size
            draw_label(16, 62, 0.5f, 0.40f, C2D_Color32(200, 210, 230, 255), "Gauge Size:");
            C2D_DrawRectSolid(140, 56, 0.2f, 36, 24, C2D_Color32(50, 60, 80, 255));
            draw_label(152, 60, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "-");
            char gs_str[16];
            snprintf(gs_str, sizeof(gs_str), "%.1fx", cfg->gauge_scale);
            draw_label(190, 62, 0.5f, 0.42f, C2D_Color32(0, 220, 255, 255), gs_str);
            C2D_DrawRectSolid(240, 56, 0.2f, 36, 24, C2D_Color32(50, 60, 80, 255));
            draw_label(252, 60, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "+");

            // Row 2: Typography Scale
            draw_label(16, 94, 0.5f, 0.40f, C2D_Color32(200, 210, 230, 255), "Text Scale:");
            C2D_DrawRectSolid(140, 88, 0.2f, 36, 24, C2D_Color32(50, 60, 80, 255));
            draw_label(152, 92, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "-");
            char ts_str[16];
            snprintf(ts_str, sizeof(ts_str), "%.1fx", cfg->text_scale);
            draw_label(190, 94, 0.5f, 0.42f, C2D_Color32(0, 220, 255, 255), ts_str);
            C2D_DrawRectSolid(240, 88, 0.2f, 36, 24, C2D_Color32(50, 60, 80, 255));
            draw_label(252, 92, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "+");

            // Row 3: 3D Model Scale
            draw_label(16, 126, 0.5f, 0.40f, C2D_Color32(200, 210, 230, 255), "3D Model:");
            C2D_DrawRectSolid(140, 120, 0.2f, 36, 24, C2D_Color32(50, 60, 80, 255));
            draw_label(152, 124, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "-");
            char ms_str[16];
            snprintf(ms_str, sizeof(ms_str), "%.1fx", cfg->model_3d_scale);
            draw_label(190, 126, 0.5f, 0.42f, C2D_Color32(0, 220, 255, 255), ms_str);
            C2D_DrawRectSolid(240, 120, 0.2f, 36, 24, C2D_Color32(50, 60, 80, 255));
            draw_label(252, 124, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "+");

            // Row 4: Shift Bar Scale
            draw_label(16, 158, 0.5f, 0.40f, C2D_Color32(200, 210, 230, 255), "Shift Bar:");
            C2D_DrawRectSolid(140, 152, 0.2f, 36, 24, C2D_Color32(50, 60, 80, 255));
            draw_label(152, 156, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "-");
            char ss_str[16];
            snprintf(ss_str, sizeof(ss_str), "%.1fx", cfg->shift_bar_scale);
            draw_label(190, 158, 0.5f, 0.42f, C2D_Color32(0, 220, 255, 255), ss_str);
            C2D_DrawRectSolid(240, 152, 0.2f, 36, 24, C2D_Color32(50, 60, 80, 255));
            draw_label(252, 156, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "+");

            // Reset Button
            C2D_DrawRectSolid(16, 192, 0.2f, 288, 28, C2D_Color32(40, 50, 70, 255));
            draw_label(65, 198, 0.5f, 0.42f, C2D_Color32(255, 255, 255, 255), "RESET ALL SCALES TO 1.0x");
            break;
        }

        case TAB_STYLES: {
            draw_label(14, 40, 0.5f, 0.48f, C2D_Color32(255, 255, 255, 255), "DASHBOARD THEMES & VISUALS");
            for (int i = 0; i < THEME_COUNT; i++) {
                float by = 68.0f + (i * 38.0f);
                bool is_active = (theme_get_current() == (dashboard_theme_id_t)i);
                u32 btn_col = is_active ? C2D_Color32(0, 150, 220, 255) : C2D_Color32(35, 42, 56, 255);

                C2D_DrawRectSolid(14, by, 0.2f, 292, 32.0f, btn_col);
                char t_str[64];
                snprintf(t_str, sizeof(t_str), "%s %s", theme_get_name((dashboard_theme_id_t)i), is_active ? "(ACTIVE)" : "");
                draw_label(24, by + 8.0f, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), t_str);
            }
            break;
        }

        case TAB_SHARE_QR: {
            draw_label(14, 40, 0.5f, 0.48f, C2D_Color32(255, 255, 255, 255), "LAYOUT & SCALING QR SHARING");
            C2D_DrawRectSolid(14, 68, 0.2f, 292, 36.0f, C2D_Color32(0, 140, 200, 255));
            draw_label(45, 78, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "GENERATE LAYOUT QR CODE");

            C2D_DrawRectSolid(14, 114, 0.2f, 292, 36.0f, C2D_Color32(60, 160, 80, 255));
            draw_label(45, 124, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "SCAN QR WITH 3DS CAMERA");

            C2D_DrawRectSolid(14, 160, 0.2f, 292, 36.0f, C2D_Color32(45, 52, 68, 255));
            draw_label(60, 170, 0.5f, 0.45f, C2D_Color32(255, 255, 255, 255), "SAVE LAYOUT TO SD CARD");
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

    if (s_editing_slot >= 0) {
        if (touch.py >= 200 && touch.py <= 230) {
            s_editing_slot = -1;
            return;
        }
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

    // Tab Switching
    if (touch.py < 30) {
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
            if (touch.py >= 38 && touch.py <= 66) {
                layout_cycle_style();
                layout_save_to_sd();
            } else if (touch.py >= 72 && touch.py <= 100 && touch.px < 160) {
                cfg->units = (cfg->units == UNITS_IMPERIAL) ? UNITS_METRIC : UNITS_IMPERIAL;
                layout_save_to_sd();
            } else if (touch.py >= 126 && touch.py <= 154) {
                s_editing_slot = (touch.px < 160) ? 0 : 1;
            } else if (touch.py >= 160 && touch.py <= 188) {
                s_editing_slot = (touch.px < 160) ? 2 : 3;
            }
            break;

        case TAB_DYNAMICS:
            if (touch.py >= 60 && touch.py <= 92) {
                layout_set_style(LAYOUT_3D_CAR_MODEL);
            } else if (touch.py >= 98 && touch.py <= 130) {
                layout_set_style(LAYOUT_DYNAMICS_RADAR);
            } else if (touch.py >= 136 && touch.py <= 168) {
                layout_set_style(LAYOUT_5CYL_PENTAGRAM);
            } else if (touch.py >= 174 && touch.py <= 206) {
                layout_set_style(LAYOUT_TRANSMISSION_HUD);
            }
            layout_save_to_sd();
            break;

        case TAB_SCALE:
            // Gauge scale
            if (touch.py >= 56 && touch.py <= 80) {
                if (touch.px >= 140 && touch.px <= 176) layout_adjust_gauge_scale(-0.1f);
                else if (touch.px >= 240 && touch.px <= 276) layout_adjust_gauge_scale(+0.1f);
            }
            // Text scale
            else if (touch.py >= 88 && touch.py <= 112) {
                if (touch.px >= 140 && touch.px <= 176) layout_adjust_text_scale(-0.1f);
                else if (touch.px >= 240 && touch.px <= 276) layout_adjust_text_scale(+0.1f);
            }
            // 3D Model scale
            else if (touch.py >= 120 && touch.py <= 144) {
                if (touch.px >= 140 && touch.px <= 176) layout_adjust_model_scale(-0.1f);
                else if (touch.px >= 240 && touch.px <= 276) layout_adjust_model_scale(+0.1f);
            }
            // Shift Bar scale
            else if (touch.py >= 152 && touch.py <= 176) {
                if (touch.px >= 140 && touch.px <= 176) layout_adjust_shift_scale(-0.1f);
                else if (touch.px >= 240 && touch.px <= 276) layout_adjust_shift_scale(+0.1f);
            }
            // Reset All
            else if (touch.py >= 192 && touch.py <= 220) {
                cfg->gauge_scale = 1.0f;
                cfg->tile_scale = 1.0f;
                cfg->text_scale = 1.0f;
                cfg->model_3d_scale = 1.0f;
                cfg->shift_bar_scale = 1.0f;
            }
            layout_save_to_sd();
            break;

        case TAB_STYLES:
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
            if (touch.py >= 68 && touch.py <= 104) {
                qr_manager_show_current_layout();
            } else if (touch.py >= 114 && touch.py <= 150) {
                qr_manager_start_scanner();
            } else if (touch.py >= 160 && touch.py <= 196) {
                layout_save_to_sd();
            }
            break;

        default:
            break;
    }
}

void ui_handle_keys(u32 kDown) {
    if (kDown & KEY_B) {
        if (qr_manager_get_state() != QR_VIEW_NONE) qr_manager_close();
        else if (s_editing_slot >= 0) s_editing_slot = -1;
    }
    if (kDown & KEY_X) {
        theme_cycle_next();
        layout_get_current()->theme = theme_get_current();
        layout_save_to_sd();
    }
    if (kDown & KEY_Y) {
        layout_cycle_style();
        layout_save_to_sd();
    }
    if (s_editing_slot >= 0) {
        if ((kDown & KEY_DUP) && s_pid_scroll_offset > 0) s_pid_scroll_offset--;
        if ((kDown & KEY_DDOWN) && s_pid_scroll_offset < PID_COUNT - 6) s_pid_scroll_offset++;
    }
}
