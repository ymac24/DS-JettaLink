#include "ui.h"
#include "qr_manager.h"
#include "media_bridge.h"
#include "bt_bridge.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

#define DEG2RAD (3.14159265f / 180.0f)

static C2D_TextBuf s_text_buf;
static bottom_tab_t s_active_tab = TAB_GAUGES;
static bool s_call_hud_minimized = false;
static bt_call_state_t s_prev_ui_call_state = BT_CALL_IDLE;

// 4.1 Static Dial Backdrop Baking Cache (2x 256x256 VRAM Textures: 0=RPM, 1=Speed)
static C3D_Tex            s_dial_tex[2];
static C3D_RenderTarget*  s_dial_rt[2] = { NULL, NULL };
static Tex3DS_SubTexture  s_dial_subtex[2];
static C2D_Image          s_dial_img[2];
static bool               s_dial_baked_ready = false;
static dashboard_theme_id_t s_dial_cached_theme = (dashboard_theme_id_t)-1;
static float              s_dial_cached_scale = -1.0f;

static const float s_tick_cos[11] = {
    -0.70710678f, -0.95105652f, -0.98768834f, -0.80901699f, -0.45399050f,
     0.00000000f,  0.45399050f,  0.80901699f,  0.98768834f,  0.95105652f,  0.70710678f
};
static const float s_tick_sin[11] = {
     0.70710678f,  0.30901699f, -0.15643447f, -0.58778525f, -0.89100652f,
    -1.00000000f, -0.89100652f, -0.58778525f, -0.15643447f,  0.30901699f,  0.70710678f
};

static void draw_dial_backdrop_geometry(float cx, float cy, float r, float scale,
                                        float min_val, float max_val, float warn_val, float redline_val,
                                        const theme_palette_t* pal) {
    C2D_DrawCircleSolid(cx, cy, 0.1f, r + (5.0f * scale), pal->cluster_bezel);
    C2D_DrawCircleSolid(cx, cy, 0.15f, r, pal->dial_face);
    C2D_DrawCircleSolid(cx, cy, 0.2f, r - (4.0f * scale), pal->dial_glow);

    for (int i = 0; i <= 10; i++) {
        float frac = (float)i * 0.1f;
        float r_inner = r - ((i % 2 == 0) ? (14.0f * scale) : (8.0f * scale));
        float r_outer = r - (3.0f * scale);

        float x1 = cx + s_tick_cos[i] * r_inner;
        float y1 = cy + s_tick_sin[i] * r_inner;
        float x2 = cx + s_tick_cos[i] * r_outer;
        float y2 = cy + s_tick_sin[i] * r_outer;

        float tick_val = min_val + (frac * (max_val - min_val));
        u32 tick_col = (tick_val >= redline_val) ? pal->redline_color :
                       ((tick_val >= warn_val) ? pal->warn_color :
                       ((i % 2 == 0) ? pal->dial_tick_major : pal->dial_tick_minor));

        C2D_DrawLine(x1, y1, tick_col, x2, y2, tick_col, 2.0f * scale, 0.25f);
    }
}

void ui_init(void) {
    s_text_buf = C2D_TextBufNew(8192);
    s_active_tab = TAB_GAUGES;

    s_dial_baked_ready = true;
    for (int i = 0; i < 2; i++) {
        if (!C3D_TexInitVRAM(&s_dial_tex[i], 256, 256, GPU_RGBA8)) {
            s_dial_baked_ready = false;
            continue;
        }
        s_dial_rt[i] = C3D_RenderTargetCreateFromTex(&s_dial_tex[i], GPU_TEXFACE_2D, 0, (C3D_DEPTHTYPE)-1);
        if (!s_dial_rt[i]) {
            s_dial_baked_ready = false;
            continue;
        }
        s_dial_subtex[i].width  = 256;
        s_dial_subtex[i].height = 256;
        s_dial_subtex[i].left   = 0.0f;
        s_dial_subtex[i].top    = 1.0f;
        s_dial_subtex[i].right  = 1.0f;
        s_dial_subtex[i].bottom = 0.0f;
        s_dial_img[i].tex    = &s_dial_tex[i];
        s_dial_img[i].subtex = &s_dial_subtex[i];
    }
    s_dial_cached_theme = (dashboard_theme_id_t)-1;
    s_dial_cached_scale = -1.0f;
}

void ui_cleanup(void) {
    for (int i = 0; i < 2; i++) {
        if (s_dial_rt[i]) {
            C3D_RenderTargetDelete(s_dial_rt[i]);
            s_dial_rt[i] = NULL;
        }
        C3D_TexDelete(&s_dial_tex[i]);
    }
    s_dial_baked_ready = false;

    if (s_text_buf) {
        C2D_TextBufDelete(s_text_buf);
        s_text_buf = NULL;
    }
}

void ui_prepare_baked_dials(const theme_palette_t* pal, const layout_config_t* cfg) {
    if (!s_dial_baked_ready || !pal || !cfg) return;

    dashboard_theme_id_t cur_t = theme_get_current();
    if (s_dial_cached_theme == cur_t && fabsf(s_dial_cached_scale - cfg->gauge_scale) < 0.005f) {
        return; // Cached VRAM dial backdrops are still valid!
    }

    float r = 75.0f * cfg->gauge_scale;
    float sc = cfg->gauge_scale;

    // Bake Dial 0: RPM (0..7000, warn 5800, redline 6400)
    C2D_TargetClear(s_dial_rt[0], C2D_Color32(0, 0, 0, 0));
    C2D_SceneBegin(s_dial_rt[0]);
    draw_dial_backdrop_geometry(128.0f, 128.0f, r, sc, 0.0f, 7000.0f, 5800.0f, 6400.0f, pal);

    // Bake Dial 1: Speed (0..160, warn 85, redline 120)
    C2D_TargetClear(s_dial_rt[1], C2D_Color32(0, 0, 0, 0));
    C2D_SceneBegin(s_dial_rt[1]);
    draw_dial_backdrop_geometry(128.0f, 128.0f, r, sc, 0.0f, 160.0f, 85.0f, 120.0f, pal);

    s_dial_cached_theme = cur_t;
    s_dial_cached_scale = cfg->gauge_scale;
}

bottom_tab_t ui_get_active_tab(void) {
    return s_active_tab;
}

void ui_cycle_tab(int delta) {
    int next = ((int)s_active_tab + delta + TAB_COUNT) % TAB_COUNT;
    s_active_tab = (bottom_tab_t)next;
}

// D.1 Stereoscopic 3D Depth Layering (Negative = recessed BG, Positive = pop-out FG HUD)
static float stereo_layer_offset(gfx3dSide_t side, float slider, float depth_layer, bool enabled) {
    if (!enabled || slider <= 0.001f) return 0.0f;
    float eye_sign = (side == GFX_LEFT) ? 1.0f : -1.0f;
    return eye_sign * depth_layer * slider * 10.0f;
}

static void draw_label(float x, float y, float z, float size, u32 color, const char* str) {
    if (!s_text_buf || !str) return;
    layout_config_t* cfg = layout_get_current();
    float final_size = size * cfg->text_scale;
    C2D_Text text;
    C2D_TextParse(&text, s_text_buf, str);
    C2D_DrawText(&text, C2D_WithColor, x, y, z, final_size, final_size, color);
}

// -------------------------------------------------------------
// Gauge Rendering Helper (Static VRAM Dial Cache + Dynamic Needle)
// -------------------------------------------------------------
static void draw_circular_gauge(float cx, float cy, float radius, float val, float min_val, float max_val,
                                float warn_val, float redline_val, const char* title, const char* unit,
                                float parallax_offset, const theme_palette_t* pal, float scale) {
    float r = radius * scale;
    float bg_x = cx - parallax_offset * 1.5f;

    float start_angle = 135.0f;
    float sweep_angle = 270.0f;

    int slot = (max_val > 1000.0f) ? 0 : 1;
    if (s_dial_baked_ready && s_dial_cached_scale > 0.0f) {
        float img_sc = r / (75.0f * s_dial_cached_scale);
        C2D_DrawImageAt(s_dial_img[slot], bg_x - (128.0f * img_sc), cy - (128.0f * img_sc),
                        0.15f, NULL, img_sc, img_sc);
    } else {
        draw_dial_backdrop_geometry(bg_x, cy, r, scale, min_val, max_val, warn_val, redline_val, pal);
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
// Layout 4: 3D Wireframe Jetta + Mii Co-Pilot in Cockpit
// -------------------------------------------------------------
static void render_layout_3d_car(float parallax, const theme_palette_t* pal, layout_config_t* cfg) {
    float cx = 200.0f + parallax * 3.0f;
    float cy = 120.0f;
    float scale = cfg->model_3d_scale;

    // Draw top-down wireframe chassis
    u32 wire_col = pal->dial_tick_major;
    float w = 60.0f * scale;
    float h = 120.0f * scale;

    // Outer car body perimeter
    C2D_DrawRectSolid(cx - w, cy - h, 0.2f, w * 2.0f, h * 2.0f, pal->dial_face);
    C2D_DrawLine(cx - w, cy - h, wire_col, cx + w, cy - h, wire_col, 2.0f, 0.25f);
    C2D_DrawLine(cx + w, cy - h, wire_col, cx + w, cy + h, wire_col, 2.0f, 0.25f);
    C2D_DrawLine(cx + w, cy + h, wire_col, cx - w, cy + h, wire_col, 2.0f, 0.25f);
    C2D_DrawLine(cx - w, cy + h, wire_col, cx - w, cy - h, wire_col, 2.0f, 0.25f);

    // Windshield & Rear glass lines
    C2D_DrawLine(cx - w * 0.8f, cy - h * 0.3f, wire_col, cx + w * 0.8f, cy - h * 0.3f, wire_col, 2.0f, 0.25f);
    C2D_DrawLine(cx - w * 0.8f, cy + h * 0.4f, wire_col, cx + w * 0.8f, cy + h * 0.4f, wire_col, 2.0f, 0.25f);

    // Front wheels (Steerable from G85 Steering Angle PID)
    float steer_rad = (g_telemetry.values[PID_STEERING_ANGLE] * 0.08f) * DEG2RAD;
    float cos_s = cosf(steer_rad);
    float sin_s = sinf(steer_rad);
    float tw = 10.0f * scale;
    float th = 24.0f * scale;

    // Front Left Tire
    C2D_DrawRectSolid((cx - w - 8.0f) + sin_s * 4.0f, (cy - h * 0.65f) - cos_s * 4.0f, 0.3f, tw, th, pal->cluster_bezel);
    // Front Right Tire
    C2D_DrawRectSolid((cx + w - 2.0f) + sin_s * 4.0f, (cy - h * 0.65f) - cos_s * 4.0f, 0.3f, tw, th, pal->cluster_bezel);
    // Rear Tires
    C2D_DrawRectSolid(cx - w - 8.0f, cy + h * 0.65f, 0.3f, tw, th, pal->cluster_bezel);
    C2D_DrawRectSolid(cx + w - 2.0f, cy + h * 0.65f, 0.3f, tw, th, pal->cluster_bezel);

    // Seated Mii Co-Pilot rendering inside car cockpit
    if (g_mii.mode == MII_MODE_INSIDE_CAR) {
        mii_copilot_render_top(cx, cy, scale);
    }

    draw_label(20.0f, 20.0f, 0.5f, 0.45f, pal->text_primary, "2013 JETTA 2.5L SE - 3D CHASSIS");
    if (g_mii.mode == MII_MODE_INSIDE_CAR) {
        draw_label(20.0f, 38.0f, 0.5f, 0.38f, pal->needle_color, "Mii Co-Pilot: SEATED IN COCKPIT");
    }
}

// -------------------------------------------------------------
// Layout 11: Speed Camera Distance & 4-Wheel Tire Imbalance Radar
// -------------------------------------------------------------
static void render_layout_safety_radar(const theme_palette_t* pal, layout_config_t* cfg) {
    // Top Half: Camera Radar Card
    C2D_DrawRectSolid(10.0f, 10.0f, 0.2f, 380.0f, 95.0f, pal->dial_face);
    C2D_DrawRectSolid(10.0f, 10.0f, 0.15f, 380.0f, 3.0f, pal->cluster_bezel);

    const active_camera_alert_t* alert = safety_get_active_alert();
    if (alert->active) {
        u32 alert_col = alert->over_speed ? pal->redline_color : pal->warn_color;
        char a_buf[64], d_buf[64];
        const char* type_str = (alert->type == CAMERA_SPEED) ? "SPEED CAMERA" :
                              ((alert->type == CAMERA_RED_LIGHT) ? "RED LIGHT CAMERA" : "SPEED TRAP RADAR");
        snprintf(a_buf, sizeof(a_buf), "ALERT: %s ahead! (Limit %d MPH)", type_str, alert->speed_limit_mph);
        snprintf(d_buf, sizeof(d_buf), "DISTANCE: %.0f FT | %s", alert->distance_feet, alert->name);

        C2D_DrawRectSolid(15.0f, 15.0f, 0.25f, 370.0f, 85.0f, C2D_Color32(60, 15, 15, 255));
        draw_label(25.0f, 24.0f, 0.5f, 0.58f, alert_col, a_buf);
        draw_label(25.0f, 52.0f, 0.5f, 0.44f, pal->text_primary, d_buf);

        if (alert->over_speed) {
            draw_label(25.0f, 75.0f, 0.5f, 0.42f, pal->redline_color, "SLOW DOWN! SPEED EXCEEDED!");
        } else {
            draw_label(25.0f, 75.0f, 0.5f, 0.40f, C2D_Color32(0, 230, 100, 255), "Speed within safety limit.");
        }
    } else {
        draw_label(25.0f, 24.0f, 0.5f, 0.52f, pal->text_primary, "RADAR SAFETY: NO CAMERAS DETECTED");
        draw_label(25.0f, 50.0f, 0.5f, 0.40f, pal->text_secondary, "GPS Camera database scanning active route corridor (1500ft).");
        draw_label(25.0f, 72.0f, 0.5f, 0.38f, C2D_Color32(0, 200, 120, 255), "Status: Speed & Red Light Camera Radar ONLINE");
    }

    // Bottom Half: 4-Wheel ABS Passive Tire Tread & Pressure Imbalance Monitor
    C2D_DrawRectSolid(10.0f, 115.0f, 0.2f, 380.0f, 115.0f, pal->dial_face);
    const tire_monitor_t* tire = safety_get_tire_state();

    if (!tire->enabled) {
        // Strict specification: Default is OFF
        draw_label(25.0f, 130.0f, 0.5f, 0.50f, pal->warn_color, "TIRE TREAD & PRESSURE MONITOR: [DISABLED]");
        draw_label(25.0f, 158.0f, 0.5f, 0.40f, pal->text_secondary, "Passive ABS wheel speed differential analysis is currently turned OFF.");
        draw_label(25.0f, 182.0f, 0.5f, 0.42f, C2D_Color32(0, 220, 255, 255), "Tap [SAFETY TAB -> TIRE MON: ON] on bottom screen to activate.");
    } else {
        draw_label(20.0f, 122.0f, 0.5f, 0.42f, pal->text_primary, "ABS TIRE DIFFERENTIAL & TREAD MONITOR (50Hz CAN):");

        // Mini top-down chassis for 4 tires
        float tx = 190.0f;
        float ty = 175.0f;
        C2D_DrawRectSolid(tx - 35.0f, ty - 32.0f, 0.25f, 70.0f, 64.0f, pal->cluster_bezel);

        // 4 Tires with deviation %
        char fl_s[16], fr_s[16], rl_s[16], rr_s[16];
        snprintf(fl_s, sizeof(fl_s), "FL: %+.1f%%", tire->dev_fl);
        snprintf(fr_s, sizeof(fr_s), "FR: %+.1f%%", tire->dev_fr);
        snprintf(rl_s, sizeof(rl_s), "RL: %+.1f%%", tire->dev_rl);
        snprintf(rr_s, sizeof(rr_s), "RR: %+.1f%%", tire->dev_rr);

        u32 col_fl = tire->alert_fl ? pal->redline_color : C2D_Color32(0, 230, 100, 255);
        u32 col_fr = tire->alert_fr ? pal->redline_color : C2D_Color32(0, 230, 100, 255);
        u32 col_rl = tire->alert_rl ? pal->redline_color : C2D_Color32(0, 230, 100, 255);
        u32 col_rr = tire->alert_rr ? pal->redline_color : C2D_Color32(0, 230, 100, 255);

        draw_label(25.0f, 148.0f, 0.5f, 0.42f, col_fl, fl_s);
        draw_label(280.0f, 148.0f, 0.5f, 0.42f, col_fr, fr_s);
        draw_label(25.0f, 192.0f, 0.5f, 0.42f, col_rl, rl_s);
        draw_label(280.0f, 192.0f, 0.5f, 0.42f, col_rr, rr_s);

        if (!tire->calibrated) {
            draw_label(110.0f, 215.0f, 0.5f, 0.36f, pal->warn_color, "Calibrating baseline... (Drive straight)");
        } else if (tire->severe_imbalance) {
            draw_label(110.0f, 215.0f, 0.5f, 0.38f, pal->redline_color, "WARNING: Severe Tire Pressure / Tread Imbalance!");
        } else {
            draw_label(125.0f, 215.0f, 0.5f, 0.36f, C2D_Color32(0, 230, 120, 255), "All 4 Tire Rolling Radii Balanced");
        }
    }
}

// -------------------------------------------------------------
// Layout 12: Live Trip Fuel Cost & Animated Hypermiling Guy Mascot
// -------------------------------------------------------------
static void render_layout_hypermiling_coach(const theme_palette_t* pal, layout_config_t* cfg) {
    C2D_DrawRectSolid(10.0f, 10.0f, 0.2f, 380.0f, 220.0f, pal->dial_face);
    C2D_DrawRectSolid(10.0f, 10.0f, 0.15f, 380.0f, 3.0f, pal->cluster_bezel);

    const fuel_coach_state_t* coach = fuel_coach_get_state();

    if (!coach->coach_enabled) {
        // Strict user specification: Default is OFF
        draw_label(25.0f, 35.0f, 0.5f, 0.55f, pal->warn_color, "HYPERMILING GUY & FUEL COACH: [DISABLED]");
        draw_label(25.0f, 75.0f, 0.5f, 0.42f, pal->text_secondary, "Live trip fuel cost and driving coach are currently turned OFF.");
        draw_label(25.0f, 105.0f, 0.5f, 0.42f, pal->text_secondary, "Stores preference safely in SD configuration.");
        draw_label(25.0f, 145.0f, 0.5f, 0.46f, C2D_Color32(0, 220, 255, 255), "Tap [SAFETY TAB -> HYPERMILING GUY: ON] on bottom screen to activate!");

        char p_buf[64];
        snprintf(p_buf, sizeof(p_buf), "Configured Gas Price: $%.2f/gal (%s)", coach->gas_price_per_gal, coach->price_area_str);
        draw_label(25.0f, 190.0f, 0.5f, 0.40f, pal->text_primary, p_buf);
        return;
    }

    // Left Column: Live Trip Financial Telemetry
    draw_label(25.0f, 22.0f, 0.5f, 0.52f, pal->text_primary, "LIVE TRIP FUEL COST & EFFICIENCY");

    char c1[48], c2[48], c3[48], c4[48], c5[48];
    snprintf(c1, sizeof(c1), "Trip Fuel Cost:  $%.2f", coach->trip_fuel_cost);
    snprintf(c2, sizeof(c2), "Cost Per Mile:   $%.2f / mi", coach->cost_per_mile);
    snprintf(c3, sizeof(c3), "Gas Consumed:    %.2f gal ($%.2f/gal)", coach->trip_gallons, coach->gas_price_per_gal);
    snprintf(c4, sizeof(c4), "Instant MPG:     %.1f MPG", coach->instant_mpg);
    snprintf(c5, sizeof(c5), "Trip Average:    %.1f MPG (%.1f mi)", coach->avg_trip_mpg, coach->trip_distance_miles);

    draw_label(25.0f, 54.0f, 0.5f, 0.50f, C2D_Color32(0, 230, 120, 255), c1);
    draw_label(25.0f, 82.0f, 0.5f, 0.44f, pal->text_primary, c2);
    draw_label(25.0f, 106.0f, 0.5f, 0.40f, pal->text_secondary, c3);
    draw_label(25.0f, 130.0f, 0.5f, 0.44f, (coach->instant_mpg > 25.0f) ? C2D_Color32(0, 220, 255, 255) : pal->warn_color, c4);
    draw_label(25.0f, 154.0f, 0.5f, 0.42f, pal->text_primary, c5);

    // Dynamic Coach Tip Box
    C2D_DrawRectSolid(20.0f, 185.0f, 0.25f, 240.0f, 35.0f, C2D_Color32(25, 32, 45, 255));
    draw_label(28.0f, 194.0f, 0.5f, 0.38f, C2D_Color32(255, 220, 80, 255), coach->coach_tip);

    // Right Column: Animated "Hypermiling Guy" Character / Mascot
    float hx = 320.0f;
    float hy = 95.0f + sinf(coach->coach_anim_phase) * 5.0f; // Bobbing animation

    // Head
    u32 face_col = (coach->mood == COACH_MOOD_HAPPY) ? C2D_Color32(100, 220, 100, 255) :
                   ((coach->mood == COACH_MOOD_NEUTRAL) ? C2D_Color32(230, 210, 80, 255) : C2D_Color32(240, 80, 80, 255));
    C2D_DrawCircleSolid(hx, hy, 0.3f, 32.0f, face_col);

    // Eyes
    C2D_DrawCircleSolid(hx - 10.0f, hy - 6.0f, 0.35f, 4.0f, C2D_Color32(20, 20, 20, 255));
    C2D_DrawCircleSolid(hx + 10.0f, hy - 6.0f, 0.35f, 4.0f, C2D_Color32(20, 20, 20, 255));

    // Mouth
    if (coach->mood == COACH_MOOD_HAPPY) {
        // Big smile
        C2D_DrawCircleSolid(hx, hy + 10.0f, 0.35f, 10.0f, C2D_Color32(20, 20, 20, 255));
        C2D_DrawCircleSolid(hx, hy + 7.0f, 0.36f, 10.0f, face_col);
    } else if (coach->mood == COACH_MOOD_NEUTRAL) {
        // Straight line
        C2D_DrawRectSolid(hx - 8.0f, hy + 10.0f, 0.35f, 16.0f, 3.0f, C2D_Color32(20, 20, 20, 255));
    } else {
        // Frown / Shocked open mouth
        C2D_DrawCircleSolid(hx, hy + 12.0f, 0.35f, 8.0f, C2D_Color32(20, 20, 20, 255));
    }

    // Mascot Hat (Eco Leaf Cap)
    C2D_DrawRectSolid(hx - 24.0f, hy - 32.0f, 0.38f, 48.0f, 10.0f, C2D_Color32(30, 140, 60, 255));
    draw_label(hx - 36.0f, hy + 40.0f, 0.5f, 0.40f, pal->text_primary, "HYPERMILING GUY");
    char sc[32];
    snprintf(sc, sizeof(sc), "Eco Score: %d/100", coach->eco_score);
    draw_label(hx - 32.0f, hy + 58.0f, 0.5f, 0.38f, face_col, sc);
}

// -------------------------------------------------------------
// Layout 13: Service & Maintenance Interval Tracker HUD
// -------------------------------------------------------------
static void render_layout_service_tracker(const theme_palette_t* pal, layout_config_t* cfg) {
    C2D_DrawRectSolid(10.0f, 10.0f, 0.2f, 380.0f, 220.0f, pal->dial_face);
    C2D_DrawRectSolid(10.0f, 10.0f, 0.15f, 380.0f, 3.0f, pal->cluster_bezel);

    const maintenance_state_t* maint = maintenance_get_state();

    char head_buf[64];
    snprintf(head_buf, sizeof(head_buf), "SERVICE TRACKER - CURRENT ODOMETER: %lu MILES", (unsigned long)maint->current_odometer);
    draw_label(20.0f, 18.0f, 0.5f, 0.46f, pal->text_primary, head_buf);

    for (int i = 0; i < SERVICE_ITEM_COUNT; i++) {
        float row_y = 44.0f + (i * 28.0f);
        const service_item_t* item = &maint->items[i];

        u32 status_col = item->overdue ? pal->redline_color :
                        (item->warning ? pal->warn_color : C2D_Color32(0, 230, 100, 255));

        // Name and spec
        draw_label(20.0f, row_y, 0.5f, 0.38f, pal->text_primary, item->name);
        draw_label(160.0f, row_y, 0.5f, 0.32f, pal->text_secondary, item->spec);

        // Remaining miles / Status
        char rem_buf[32];
        if (item->overdue) {
            snprintf(rem_buf, sizeof(rem_buf), "OVERDUE (%ld mi)", (long)item->miles_remaining);
        } else {
            snprintf(rem_buf, sizeof(rem_buf), "%ld mi remaining", (long)item->miles_remaining);
        }
        draw_label(275.0f, row_y, 0.5f, 0.38f, status_col, rem_buf);

        // Underline separator
        C2D_DrawLine(20.0f, row_y + 24.0f, pal->dial_tick_minor, 380.0f, row_y + 24.0f, pal->dial_tick_minor, 1.0f, 0.25f);
    }

    if (maint->last_reset_message[0] != '\0') {
        draw_label(20.0f, 212.0f, 0.5f, 0.34f, C2D_Color32(0, 220, 255, 255), maint->last_reset_message);
    }
}

// -------------------------------------------------------------
// D.4 Modular Split-Pane Top Screen HUD Module Renderer (8 Options)
// -------------------------------------------------------------
static void render_split_pane_module(split_pane_module_t mod, float x, float y, float w, float h,
                                     float dx_bg, float dx_mid, float dx_fg,
                                     const theme_palette_t* pal, layout_config_t* cfg) {
    float bg_x = x + dx_bg;
    C2D_DrawRectSolid(bg_x, y, 0.12f, w, h, pal->dial_face);
    C2D_DrawRectSolid(bg_x, y, 0.14f, w, 14.0f, pal->cluster_bezel);
    draw_label(x + 6.0f + dx_mid, y + 2.0f, 0.5f, 0.28f, pal->text_primary,
               layout_get_split_pane_name(mod));

    float body_y = y + 16.0f;
    float body_h = h - 18.0f;

    switch (mod) {
        case SPLIT_PANE_NAV_MAP:
            nav_render_top_map(x + dx_bg, body_y, w, body_h, cfg->map_scale * 0.85f);
            if (g_nav.is_navigating) {
                nav_render_turn_banner(x + dx_mid, body_y, w, 44.0f);
            }
            break;

        case SPLIT_PANE_TELEMETRY_DIALS: {
            float rpm = telemetry_get_value(PID_ENGINE_RPM, cfg->units);
            float spd = telemetry_get_value(PID_VEHICLE_SPEED, cfg->units);
            float cx = x + (w * 0.5f);
            draw_circular_gauge(cx, y + 66.0f, 44.0f, spd, 0, 160, 85, 120, "SPEED",
                                telemetry_get_unit(PID_VEHICLE_SPEED, cfg->units), dx_mid, pal, cfg->gauge_scale * 0.72f);
            draw_circular_gauge(cx, y + 164.0f, 40.0f, rpm, 0, 7000, 5800, 6400, "RPM", "x1000",
                                dx_mid, pal, cfg->gauge_scale * 0.68f);
            vag_gear_t gear = (vag_gear_t)(int)g_telemetry.values[PID_CURRENT_GEAR];
            char g_str[16];
            snprintf(g_str, sizeof(g_str), "GEAR:%s", telemetry_get_gear_string(gear));
            draw_label(x + 8.0f + dx_fg, y + h - 18.0f, 0.6f, 0.34f, pal->needle_color, g_str);
            break;
        }

        case SPLIT_PANE_ELEVATION_GRADE: {
            env_render_elevation_strip(x + 4.0f, body_y + 2.0f, w - 8.0f, 76.0f, dx_bg, cfg->units);
            char g_buf[48], r_buf[64];
            snprintf(g_buf, sizeof(g_buf), "SLOPE: %+.1f%% -> %+.1f%%",
                     g_env_grade.current_grade_pct, g_env_grade.upcoming_grade_pct);
            draw_label(x + 8.0f + dx_mid, body_y + 86.0f, 0.5f, 0.31f, pal->text_primary, g_buf);

            u32 rec_bg = g_env_grade.gear_advisory_active ?
                         C2D_Color32(195, 95, 10, 245) : C2D_Color32(30, 65, 45, 240);
            C2D_DrawRectSolid(x + 8.0f + dx_fg, body_y + 106.0f, 0.55f, w - 16.0f, 44.0f, rec_bg);
            snprintf(r_buf, sizeof(r_buf), "SUGGESTED 09G: [%s]", g_env_grade.suggested_gear_str);
            draw_label(x + 14.0f + dx_fg, body_y + 112.0f, 0.6f, 0.36f, C2D_Color32(255, 255, 255, 255), r_buf);
            draw_label(x + 14.0f + dx_fg, body_y + 132.0f, 0.6f, 0.25f, C2D_Color32(255, 230, 140, 255), g_env_grade.gear_advisory_reason);

            char rt_buf[48];
            snprintf(rt_buf, sizeof(rt_buf), "ROTORS: %.0f%s | EFF %.0f%%",
                     (cfg->units == UNITS_IMPERIAL) ? g_brake_thermal.rotor_temp_f : g_brake_thermal.rotor_temp_c,
                     (cfg->units == UNITS_IMPERIAL) ? "F" : "C",
                     g_brake_thermal.decel_efficiency_pct);
            draw_label(x + 8.0f + dx_mid, body_y + 160.0f, 0.5f, 0.30f, pal->text_secondary, rt_buf);
            break;
        }

        case SPLIT_PANE_POWERTRAIN_DIAG: {
            char d1[48], d2[48], d3[48], d4[48], d5[48];
            snprintf(d1, sizeof(d1), "07K ECT: %.0f%s | OIL: %.0f%s",
                     telemetry_get_value(PID_COOLANT_TEMP, cfg->units), telemetry_get_unit(PID_COOLANT_TEMP, cfg->units),
                     telemetry_get_value(PID_OIL_TEMP, cfg->units), telemetry_get_unit(PID_OIL_TEMP, cfg->units));
            snprintf(d2, sizeof(d2), "09G ATF: %.0f%s | TCC: %s",
                     telemetry_get_value(PID_ATF_TEMP, cfg->units), telemetry_get_unit(PID_ATF_TEMP, cfg->units),
                     (g_telemetry.values[PID_TCC_LOCKUP_STATE] == 2) ? "LOCKED" : "OPEN");
            snprintf(d3, sizeof(d3), "VAC: %.1f inHg (%s)",
                     g_powertrain.idle_vacuum_inhg,
                     g_powertrain.carbon_buildup_flag ? "CARBON" : "CLEAN");
            snprintf(d4, sizeof(d4), "OCTANE: %d AKI (%.1f deg)",
                     (int)g_powertrain.estimated_octane_rating, g_powertrain.global_knock_retard_deg);
            if (g_battery_monitor.enabled) {
                snprintf(d5, sizeof(d5), "BATT %.1fV CCA:%d%% RIP:%.0fmV",
                         g_battery_monitor.current_voltage_v,
                         g_battery_monitor.cca_health_pct,
                         g_battery_monitor.ripple_mv);
            } else {
                snprintf(d5, sizeof(d5), "ECU BUS: %.1fV | FLARE: %s",
                         telemetry_get_value(PID_ECU_VOLTAGE, cfg->units),
                         g_powertrain.last_flare.warning_active ? "WARN" : "OK");
            }
            draw_label(x + 8.0f + dx_mid, body_y + 12.0f, 0.5f, 0.31f, pal->text_primary, d1);
            draw_label(x + 8.0f + dx_mid, body_y + 42.0f, 0.5f, 0.31f, pal->needle_color, d2);
            draw_label(x + 8.0f + dx_mid, body_y + 72.0f, 0.5f, 0.31f, pal->text_primary, d3);
            draw_label(x + 8.0f + dx_mid, body_y + 102.0f, 0.5f, 0.31f, pal->text_secondary, d4);
            draw_label(x + 8.0f + dx_mid, body_y + 132.0f, 0.5f, 0.31f, pal->text_secondary, d5);
            break;
        }

        case SPLIT_PANE_SAFETY_WEATHER: {
            char w1[48], w2[48], w3[48], w4[48];
            snprintf(w1, sizeof(w1), "AMB: %.1fF (%.1fC)", g_env_grade.ambient_temp_f, g_env_grade.ambient_temp_c);
            snprintf(w2, sizeof(w2), "BARO: %.1f kPa (%+.2f)", g_env_grade.baro_kpa, g_env_grade.baro_delta_kpa);
            snprintf(w3, sizeof(w3), "%s", g_env_grade.ice_status_str);
            const active_camera_alert_t* cam = safety_get_active_alert();
            if (cam && cam->active) {
                snprintf(w4, sizeof(w4), "CAM: %.0fft LIMIT %d", cam->distance_feet, cam->speed_limit_mph);
            } else {
                snprintf(w4, sizeof(w4), "CAM RADAR: CLEAR");
            }
            u32 ice_col = g_env_grade.ice_warning_active ? C2D_Color32(100, 220, 255, 255) : C2D_Color32(0, 230, 120, 255);
            draw_label(x + 8.0f + dx_mid, body_y + 14.0f, 0.5f, 0.34f, pal->text_primary, w1);
            draw_label(x + 8.0f + dx_mid, body_y + 44.0f, 0.5f, 0.31f, pal->text_secondary, w2);
            draw_label(x + 8.0f + dx_fg, body_y + 78.0f, 0.6f, 0.27f, ice_col, w3);
            draw_label(x + 8.0f + dx_fg, body_y + 114.0f, 0.6f, 0.31f, (cam && cam->active) ? pal->redline_color : pal->text_primary, w4);
            break;
        }

        case SPLIT_PANE_JUKEBOX_MEDIA: {
            bool bt = bt_bridge_is_audio_active();
            bool sp = !bt && media_bridge_is_spotify_active();
            bool playing = audio_is_active_playing();
            const char* tag_s = bt ? "[BT PHONE AUX]" : (sp ? "[SPOTIFY REMOTE]" : "[SD JUKEBOX]");
            u32 tag_c = bt ? C2D_Color32(0, 220, 185, 255) : (sp ? C2D_Color32(30, 215, 96, 255) : C2D_Color32(0, 210, 255, 255));
            draw_label(x + 8.0f + dx_mid, body_y + 4.0f, 0.5f, 0.28f, tag_c, tag_s);
            draw_label(x + 8.0f + dx_mid, body_y + 20.0f, 0.5f, 0.36f, pal->text_primary, audio_get_display_title());
            draw_label(x + 8.0f + dx_mid, body_y + 44.0f, 0.5f, 0.30f, pal->needle_color, audio_get_display_artist());
            char st_s[48], sy_s[48];
            int vol_pct = bt ? (int)(g_bt_bridge.bt_volume * 100.0f)
                             : (sp ? (int)g_media_bridge.spotify.volume_pct : (int)(g_audio.volume * 100.0f));
            snprintf(st_s, sizeof(st_s), "STATE: %s | VOL %d%%",
                     playing ? "PLAYING" : "PAUSED", vol_pct);
            snprintf(sy_s, sizeof(sy_s), "SYNTH: %s", g_synth.enabled ? synth_get_tone_name(g_synth.tone_mode) : "OFF");
            draw_label(x + 8.0f + dx_fg, body_y + 78.0f, 0.55f, 0.30f, playing ? C2D_Color32(0, 230, 120, 255) : pal->warn_color, st_s);
            draw_label(x + 8.0f + dx_mid, body_y + 106.0f, 0.5f, 0.28f, pal->text_secondary, sy_s);
            draw_label(x + 8.0f + dx_mid, body_y + 132.0f, 0.5f, 0.26f, C2D_Color32(0, 210, 255, 255),
                       g_media_bridge.upload_in_progress ? g_media_bridge.status_str :
                       (bt ? g_bt_bridge.status_str :
                        (cfg->driver_alerts_front_left_only ? "AUDIO DUCKING: FRONT-LEFT ONLY" : "AUDIO DUCKING: STEREO")));
            break;
        }

        case SPLIT_PANE_3D_JETTA_CHASSIS: {
            float cx = x + (w * 0.5f) + dx_mid;
            float cy = y + 124.0f;
            float sc = 0.65f * cfg->model_3d_scale;
            float cw = 46.0f * sc, ch = 88.0f * sc;
            C2D_DrawRectSolid(cx - cw, cy - ch, 0.25f, cw * 2.0f, ch * 2.0f, pal->bg_color);
            C2D_DrawLine(cx - cw, cy - ch, pal->dial_tick_major, cx + cw, cy - ch, pal->dial_tick_major, 2.0f, 0.3f);
            C2D_DrawLine(cx + cw, cy - ch, pal->dial_tick_major, cx + cw, cy + ch, pal->dial_tick_major, 2.0f, 0.3f);
            C2D_DrawLine(cx + cw, cy + ch, pal->dial_tick_major, cx - cw, cy + ch, pal->dial_tick_major, 2.0f, 0.3f);
            C2D_DrawLine(cx - cw, cy + ch, pal->dial_tick_major, cx - cw, cy - ch, pal->dial_tick_major, 2.0f, 0.3f);
            if (g_mii.mode == MII_MODE_INSIDE_CAR) {
                mii_copilot_render_top(cx, cy, sc);
            }
            char st_buf[32];
            snprintf(st_buf, sizeof(st_buf), "STEER: %.0f deg", g_telemetry.values[PID_STEERING_ANGLE]);
            draw_label(x + 8.0f + dx_fg, y + h - 18.0f, 0.55f, 0.29f, pal->text_primary, st_buf);
            break;
        }

        case SPLIT_PANE_GFORCE_DYNAMICS: {
            float gx = x + (w * 0.5f) + dx_mid;
            float gy = y + 114.0f;
            float gr = 58.0f;
            C2D_DrawCircleSolid(gx, gy, 0.25f, gr, pal->bg_color);
            C2D_DrawLine(gx - gr, gy, pal->dial_tick_minor, gx + gr, gy, pal->dial_tick_minor, 1.5f, 0.3f);
            C2D_DrawLine(gx, gy - gr, pal->dial_tick_minor, gx, gy + gr, pal->dial_tick_minor, 1.5f, 0.3f);
            float lat_g = g_telemetry.values[PID_G_FORCE_LAT];
            float lon_g = g_telemetry.values[PID_G_FORCE_LON];
            float px = gx + dx_fg + (lat_g * (gr * 0.7f));
            float py = gy + (lon_g * (gr * 0.7f));
            C2D_DrawCircleSolid(px, py, 0.55f, 7.0f, pal->redline_color);
            char gf_buf[48];
            snprintf(gf_buf, sizeof(gf_buf), "LAT %+.2fG | LON %+.2fG", lat_g, lon_g);
            draw_label(x + 8.0f + dx_fg, y + h - 20.0f, 0.6f, 0.29f, pal->text_primary, gf_buf);
            break;
        }

        default:
            break;
    }
}

// -------------------------------------------------------------
// Top Screen Master Render Loop (Pro V2.4 - 3D Depth + Split HUD)
// -------------------------------------------------------------
void ui_render_top_screen(gfxScreen_t screen, gfx3dSide_t side) {
    (void)screen;
    if (s_text_buf) C2D_TextBufClear(s_text_buf);
    const theme_palette_t* pal = theme_get_palette();
    layout_config_t* cfg = layout_get_current();

    C2D_DrawRectSolid(0, 0, 0.0f, 400, 240, pal->bg_color);

    float slider = osGet3DSliderState();
    bool depth_on = (pal->draw_3d_depth && cfg->stereo_3d_depth_enabled);
    if (!depth_on) slider = 0.0f;

    // D.1 3-Tier Stereoscopic Depth Layers (-0.6 BG, 0.0 Mid Focal, +0.5 Pop-Out FG)
    float dx_bg  = stereo_layer_offset(side, slider, STEREO_DEPTH_BG_FAR, depth_on);
    float dx_mid = stereo_layer_offset(side, slider, STEREO_DEPTH_MID_FOCAL, depth_on);
    float dx_fg  = stereo_layer_offset(side, slider, STEREO_DEPTH_FG_POPOUT, depth_on);
    float parallax = dx_mid + (dx_bg * 0.5f);

    // Pro V3.1 #3 Auto-Reverse Trajectory HUD (Overrides main layout while in GEAR_REVERSE)
    if (reverse_hud_is_active()) {
        reverse_hud_render_top(pal);
    }
    // Pro V3.1 #4 One-Tap Stealth Night Blackout Mode (Pure #000000 + Dim Crimson Speedo & Gear)
    else if (day_night_is_stealth_enabled()) {
        C2D_DrawRectSolid(0, 0, 0.05f, 400, 240, C2D_Color32(0, 0, 0, 255));
        float spd = telemetry_get_value(PID_VEHICLE_SPEED, cfg->units);
        char sp_s[16], gr_s[32];
        snprintf(sp_s, sizeof(sp_s), "%.0f", spd);
        snprintf(gr_s, sizeof(gr_s), "%s  |  GEAR %s",
                 telemetry_get_unit(PID_VEHICLE_SPEED, cfg->units),
                 telemetry_get_gear_string((vag_gear_t)(int)g_telemetry.values[PID_CURRENT_GEAR]));
        draw_label(135.0f, 52.0f, 0.5f, 2.20f, C2D_Color32(190, 28, 28, 255), sp_s);
        draw_label(125.0f, 154.0f, 0.5f, 0.52f, C2D_Color32(130, 30, 30, 255), gr_s);
        draw_label(10.0f, 222.0f, 0.5f, 0.26f, C2D_Color32(85, 22, 22, 255),
                   "STEALTH NIGHT MODE (TAP STYLES OR HOTKEY TO EXIT)");
    } else switch (cfg->style) {
        case LAYOUT_DUAL_DIAL: {
            float rpm = telemetry_get_value(PID_ENGINE_RPM, cfg->units);
            float spd = telemetry_get_value(PID_VEHICLE_SPEED, cfg->units);
            draw_circular_gauge(105.0f, 120.0f, 75.0f, rpm, 0, 7000, 5800, 6400, "RPM", "x1000",
                                parallax, pal, cfg->gauge_scale);
            draw_circular_gauge(295.0f, 120.0f, 75.0f, spd, 0, 160, 85, 120, "SPEED",
                                telemetry_get_unit(PID_VEHICLE_SPEED, cfg->units), parallax, pal, cfg->gauge_scale);

            // Center MFA Multi-Function Display (Pop-Out Foreground)
            C2D_DrawRectSolid(180.0f + dx_fg, 70.0f, 0.45f, 40.0f, 100.0f, pal->mfa_screen_bg);
            vag_gear_t gear = (vag_gear_t)(int)g_telemetry.values[PID_CURRENT_GEAR];
            draw_label(192.0f + dx_fg, 85.0f, 0.55f, 0.8f, pal->needle_color, telemetry_get_gear_string(gear));
            draw_label(184.0f + dx_fg, 125.0f, 0.55f, 0.35f, pal->mfa_screen_text, "09G");
            break;
        }

        case LAYOUT_3D_CAR_MODEL:
            render_layout_3d_car(parallax, pal, cfg);
            break;

        case LAYOUT_SAFETY_TIRE_RADAR:
            render_layout_safety_radar(pal, cfg);
            break;

        case LAYOUT_HYPERMILING_COACH:
            render_layout_hypermiling_coach(pal, cfg);
            break;

        case LAYOUT_SERVICE_TRACKER:
            render_layout_service_tracker(pal, cfg);
            break;

        case LAYOUT_NAV_MAP_FULL:
            nav_render_top_map(10.0f + dx_bg, 10.0f, 380.0f, 220.0f, cfg->map_scale);
            if (g_nav.is_navigating) {
                nav_render_turn_banner(10.0f + dx_mid, 10.0f, 380.0f, 48.0f);
            }
            // C.2 Elevation Profile & Suggested 09G Gear Strip along lower map edge
            env_render_elevation_strip(10.0f, 150.0f, 380.0f, 42.0f, dx_bg, cfg->units);
            break;

        case LAYOUT_NAV_SPLIT_CLUSTER:
            // D.4 Modular Split-Pane HUD (200x240 Left | 200x240 Right, user configurable options)
            render_split_pane_module(cfg->split_left_pane, 4.0f, 4.0f, 193.0f, 232.0f, dx_bg, dx_mid, dx_fg, pal, cfg);
            C2D_DrawRectSolid(199.0f, 4.0f, 0.5f, 2.0f, 232.0f, pal->cluster_bezel);
            render_split_pane_module(cfg->split_right_pane, 203.0f, 4.0f, 193.0f, 232.0f, dx_bg, dx_mid, dx_fg, pal, cfg);
            break;

        case LAYOUT_JUKEBOX_HUD: {
            // Top Half: Unified Connected Media, BT Phone & SD Jukebox Track Card
            C2D_DrawRectSolid(10.0f, 10.0f, 0.2f, 380.0f, 150.0f, pal->dial_face);
            C2D_DrawRectSolid(10.0f, 10.0f, 0.15f, 380.0f, 3.0f, pal->cluster_bezel);

            bool bt = bt_bridge_is_audio_active();
            bool sp = !bt && media_bridge_is_spotify_active();
            bool playing = audio_is_active_playing();
            u32 badge_col = bt ? C2D_Color32(14, 138, 130, 255) :
                           (sp ? C2D_Color32(24, 150, 68, 255) : C2D_Color32(0, 120, 160, 255));
            C2D_DrawRectSolid(260.0f, 18.0f, 0.25f, 120.0f, 18.0f, badge_col);
            draw_label(266.0f, 20.0f, 0.5f, 0.32f, C2D_Color32(255, 255, 255, 255),
                       bt ? "BT PHONE AUX" : (sp ? "SPOTIFY REMOTE" : "SD JUKEBOX"));

            audio_track_t* trk = audio_get_current_track();
            const char* album_str = bt ? (g_bt_bridge.track_album[0] ? g_bt_bridge.track_album : "Classic BT A2DP -> 3DS AUX")
                                       : (sp ? (g_media_bridge.spotify.album[0] ? g_media_bridge.spotify.album : "Official Spotify Web API")
                                             : (trk ? trk->album : "VW 07K 2.5L Sound Stage"));
            draw_label(24.0f, 24.0f, 0.5f, 0.58f, pal->text_primary, audio_get_display_title());
            draw_label(24.0f, 52.0f, 0.5f, 0.46f, pal->needle_color, audio_get_display_artist());
            draw_label(24.0f, 74.0f, 0.5f, 0.36f, pal->text_secondary, album_str);

            // Track Progress Bar
            uint32_t prog = audio_get_display_progress_sec();
            uint32_t dur  = audio_get_display_duration_sec();
            float frac = (dur > 0) ? ((float)prog / (float)dur) : 0.0f;
            if (frac > 1.0f) frac = 1.0f;
            C2D_DrawRectSolid(24.0f, 98.0f, 0.25f, 270.0f, 8.0f, C2D_Color32(30, 36, 48, 255));
            C2D_DrawRectSolid(24.0f, 98.0f, 0.30f, 270.0f * frac, 8.0f,
                              bt ? C2D_Color32(0, 225, 190, 255) :
                              (sp ? C2D_Color32(30, 215, 96, 255) : pal->needle_color));
            char tm_buf[32];
            snprintf(tm_buf, sizeof(tm_buf), "%lu:%02lu / %lu:%02lu %s",
                     (unsigned long)(prog / 60), (unsigned long)(prog % 60),
                     (unsigned long)(dur / 60), (unsigned long)(dur % 60),
                     playing ? ">" : "||");
            draw_label(300.0f, 94.0f, 0.5f, 0.32f, pal->text_primary, tm_buf);

            // Sound Synth + Wireless / BT Bridge Status Line
            char syn_buf[72];
            const char* bdg_st = (g_bt_bridge.bt_audio_enabled || g_bt_bridge.bt_calls_enabled)
                                 ? g_bt_bridge.status_str : g_media_bridge.status_str;
            snprintf(syn_buf, sizeof(syn_buf), "Synth: %s | %s",
                     g_synth.enabled ? "ON" : "OFF", bdg_st);
            draw_label(24.0f, 120.0f, 0.5f, 0.36f,
                       g_media_bridge.upload_in_progress ? C2D_Color32(0, 220, 255, 255) :
                       (g_synth.enabled ? C2D_Color32(0, 230, 120, 255) : pal->text_secondary), syn_buf);

            // Bottom Half: Quick Engine Strip
            C2D_DrawRectSolid(10.0f, 170.0f, 0.2f, 380.0f, 60.0f, pal->dial_face);
            float spd = telemetry_get_value(PID_VEHICLE_SPEED, cfg->units);
            float rpm = telemetry_get_value(PID_ENGINE_RPM, cfg->units);
            char s_b[64];
            snprintf(s_b, sizeof(s_b), "SPEED: %.0f %s | RPM: %.0f | GEAR: %s",
                     spd, telemetry_get_unit(PID_VEHICLE_SPEED, cfg->units), rpm,
                     telemetry_get_gear_string((vag_gear_t)(int)g_telemetry.values[PID_CURRENT_GEAR]));
            draw_label(25.0f, 185.0f, 0.5f, 0.48f, pal->text_primary, s_b);
            break;
        }

        default: {
            // General Fallback Layout
            float rpm = telemetry_get_value(PID_ENGINE_RPM, cfg->units);
            float spd = telemetry_get_value(PID_VEHICLE_SPEED, cfg->units);
            draw_circular_gauge(110.0f, 120.0f, 75.0f, rpm, 0, 7000, 5800, 6400, "RPM", "x1000",
                                parallax, pal, cfg->gauge_scale);
            draw_circular_gauge(290.0f, 120.0f, 75.0f, spd, 0, 160, 85, 120, "SPEED",
                                telemetry_get_unit(PID_VEHICLE_SPEED, cfg->units), parallax, pal, cfg->gauge_scale);
            break;
        }
    }

    // ----------------------------------------------------
    // Global Top-Screen Overlays (Pro V2.4 - Pop-Out FG Depth + FL Audio Tags)
    // ----------------------------------------------------
    float next_banner_y = 5.0f;
    const char* fl_tag = cfg->driver_alerts_front_left_only ? " [FL]" : "";

    // Compact Pop-Out Foreground Digital Speedo HUD on Map view
    if (cfg->style == LAYOUT_NAV_MAP_FULL) {
        float sp_x = 12.0f + dx_fg;
        float sp_y = 62.0f;
        C2D_DrawRectSolid(sp_x, sp_y, 0.85f, 76.0f, 26.0f, C2D_Color32(12, 18, 28, 225));
        C2D_DrawRectSolid(sp_x, sp_y, 0.84f, 76.0f, 2.0f, pal->needle_color);
        char sp_s[24];
        snprintf(sp_s, sizeof(sp_s), "%.0f %s",
                 telemetry_get_value(PID_VEHICLE_SPEED, cfg->units),
                 telemetry_get_unit(PID_VEHICLE_SPEED, cfg->units));
        draw_label(sp_x + 6.0f, sp_y + 5.0f, 0.88f, 0.44f, C2D_Color32(255, 255, 255, 255), sp_s);
    }

    // 1. Speed Camera / Red Light Warning Banner
    const active_camera_alert_t* alert = safety_get_active_alert();
    if (alert->active) {
        u32 col = alert->over_speed ? pal->redline_color : pal->warn_color;
        C2D_DrawRectSolid(50.0f + dx_fg, next_banner_y, 0.9f, 300.0f, 26.0f, col);
        char cam_msg[64];
        snprintf(cam_msg, sizeof(cam_msg), "CAMERA %d FT! LIMIT %d MPH%s",
                 (int)alert->distance_feet, alert->speed_limit_mph, fl_tag);
        draw_label(70.0f + dx_fg, next_banner_y + 5.0f, 0.95f, 0.40f, C2D_Color32(255, 255, 255, 255), cam_msg);
        next_banner_y += 28.0f;
    }

    // 2. C.1 Barometric & Ambient Road Black Ice Warning Banner
    if (g_env_grade.black_ice_enabled && g_env_grade.ice_warning_active && !g_env_grade.ice_alert_dismissed) {
        u32 ice_bg = (g_env_grade.ice_risk >= ICE_RISK_WARNING) ?
                     C2D_Color32(20, 75, 165, 245) : C2D_Color32(25, 105, 145, 235);
        u32 ice_border = (g_env_grade.ice_risk == ICE_RISK_BRIDGE_SEVERE) ?
                         C2D_Color32(255, 65, 50, 255) : C2D_Color32(110, 235, 255, 255);
        C2D_DrawRectSolid(39.0f + dx_fg, next_banner_y - 1.0f, 0.91f, 322.0f, 25.0f, ice_border);
        C2D_DrawRectSolid(40.0f + dx_fg, next_banner_y, 0.92f, 320.0f, 23.0f, ice_bg);
        char ice_msg[80];
        snprintf(ice_msg, sizeof(ice_msg), "[BLACK ICE]%s %s", fl_tag, g_env_grade.ice_status_str);
        draw_label(46.0f + dx_fg, next_banner_y + 4.0f, 0.95f, 0.33f, C2D_Color32(255, 255, 255, 255), ice_msg);
        next_banner_y += 26.0f;
    }

    // 3. C.2 Mountain Grade & Suggested 09G Gear Pill
    if (g_env_grade.grade_advisor_enabled && g_env_grade.gear_advisory_active) {
        C2D_DrawRectSolid(45.0f + dx_fg, next_banner_y, 0.92f, 310.0f, 22.0f, C2D_Color32(195, 100, 12, 240));
        char gr_msg[80];
        snprintf(gr_msg, sizeof(gr_msg), "%s%s", g_env_grade.gear_advisory_reason, fl_tag);
        draw_label(52.0f + dx_fg, next_banner_y + 4.0f, 0.95f, 0.33f, C2D_Color32(255, 255, 255, 255), gr_msg);
        next_banner_y += 24.0f;
    }

    // 4. Corner Entry Overspeed Warning Banner
    if (g_nav.corner_advisory_enabled && g_nav.active_curve.active && g_nav.active_curve.overspeed_approaching) {
        C2D_DrawRectSolid(45.0f + dx_fg, next_banner_y, 0.92f, 310.0f, 24.0f, C2D_Color32(230, 40, 20, 245));
        char crv_msg[64];
        snprintf(crv_msg, sizeof(crv_msg), "SLOW DOWN! APEX %.0f MPH IN %.0f FT%s",
                 g_nav.active_curve.advised_entry_speed_mph,
                 g_nav.active_curve.distance_to_apex_m * 3.28084f, fl_tag);
        draw_label(52.0f + dx_fg, next_banner_y + 4.0f, 0.95f, 0.36f, C2D_Color32(255, 255, 255, 255), crv_msg);
        next_banner_y += 26.0f;
    }

    // 5. Brake Thermal Fade Warning Banner
    if (g_brake_thermal.enabled && g_brake_thermal.fade_alert) {
        C2D_DrawRectSolid(40.0f + dx_fg, next_banner_y, 0.92f, 320.0f, 24.0f, C2D_Color32(230, 25, 20, 245));
        char fade_msg[72];
        snprintf(fade_msg, sizeof(fade_msg), "BRAKE FADE ALERT: ROTORS %.0f%s (EFF %.0f%%)%s",
                 (cfg->units == UNITS_IMPERIAL) ? g_brake_thermal.rotor_temp_f : g_brake_thermal.rotor_temp_c,
                 (cfg->units == UNITS_IMPERIAL) ? "F" : "C",
                 g_brake_thermal.decel_efficiency_pct, fl_tag);
        draw_label(46.0f + dx_fg, next_banner_y + 4.0f, 0.95f, 0.34f, C2D_Color32(255, 255, 255, 255), fade_msg);
        next_banner_y += 26.0f;
    }

    // 6. Cold Engine / Transmission Protection Warning Banner
    if (g_powertrain.cold_protection_enabled && g_powertrain.cold_warning_trigger) {
        C2D_DrawRectSolid(40.0f + dx_fg, next_banner_y, 0.92f, 320.0f, 24.0f, C2D_Color32(25, 100, 220, 245));
        char cold_msg[72];
        float ect = telemetry_get_value(PID_COOLANT_TEMP, cfg->units);
        float atf = telemetry_get_value(PID_ATF_TEMP, cfg->units);
        snprintf(cold_msg, sizeof(cold_msg), "COLD FLUID ALERT: <3200 RPM (ECT %.0f/ATF %.0f)%s", ect, atf, fl_tag);
        draw_label(46.0f + dx_fg, next_banner_y + 4.0f, 0.95f, 0.34f, C2D_Color32(255, 255, 255, 255), cold_msg);
        next_banner_y += 26.0f;
    }

    // 6b. Starter-Crank & Alternator Ripple Battery Health Alert Banner
    if (g_battery_monitor.enabled && g_battery_monitor.alert_active && !g_battery_monitor.alert_dismissed) {
        C2D_DrawRectSolid(40.0f + dx_fg, next_banner_y, 0.92f, 320.0f, 24.0f, C2D_Color32(190, 45, 20, 245));
        char batt_msg[80];
        snprintf(batt_msg, sizeof(batt_msg), "BATT/ALT ALERT: %s%s", g_battery_monitor.status_str, fl_tag);
        draw_label(46.0f + dx_fg, next_banner_y + 4.0f, 0.95f, 0.30f, C2D_Color32(255, 255, 255, 255), batt_msg);
        next_banner_y += 26.0f;
    }

    // 6c. 1/4 Battery Auto-Prompt Banner (PTMU <= 25%)
    if (g_power.low_battery_prompt_active) {
        C2D_DrawRectSolid(40.0f + dx_fg, next_banner_y, 0.92f, 320.0f, 24.0f, C2D_Color32(215, 115, 10, 248));
        char pwr_msg[72];
        snprintf(pwr_msg, sizeof(pwr_msg), "LOW BATT (%d%%): ENABLE POWER SAVER? [A/B]%s",
                 g_power.battery_pct_est, fl_tag);
        draw_label(46.0f + dx_fg, next_banner_y + 4.0f, 0.95f, 0.30f, C2D_Color32(255, 255, 255, 255), pwr_msg);
        next_banner_y += 26.0f;
    }

    // 6d. Pro V3.1 #4 Stealth Night Auto-Prompt Banner (Time + Sunset + Headlights)
    if (g_day_night.stealth_prompt_active) {
        C2D_DrawRectSolid(40.0f + dx_fg, next_banner_y, 0.92f, 320.0f, 24.0f, C2D_Color32(125, 20, 28, 248));
        char stl_msg[76];
        snprintf(stl_msg, sizeof(stl_msg), "STEALTH NIGHT (%s): ENABLE? [A/B]", g_day_night.stealth_prompt_reason);
        draw_label(46.0f + dx_fg, next_banner_y + 4.0f, 0.95f, 0.30f, C2D_Color32(255, 230, 220, 255), stl_msg);
        next_banner_y += 26.0f;
    }

    // 6e. Pro V3.1 #11 Compact Live Weather & Road-Freeze Pill (when enabled & online)
    if (media_bridge_is_live_weather_enabled() && g_env_grade.live_weather_valid && !day_night_is_stealth_enabled()) {
        u32 wx_bg = g_env_grade.wx_freezing_precip ? C2D_Color32(15, 115, 185, 230) : C2D_Color32(20, 32, 52, 220);
        C2D_DrawRectSolid(212.0f + dx_fg, 222.0f, 0.85f, 184.0f, 16.0f, wx_bg);
        draw_label(216.0f + dx_fg, 224.0f, 0.88f, 0.25f, C2D_Color32(220, 242, 255, 255), g_env_grade.wx_summary_str);
    }

    // 6f. Pro V3.1 #8 Ignition-OFF Trip Summary Card Overlay
    if (trip_summary_is_overlay_active()) {
        trip_summary_render_top(pal);
    }

    // 6g. v3.2_Bluetooth Incoming / Active Phone Call Banner (with live Mic A/B/C badge)
    if (bt_bridge_is_ringing()) {
        C2D_DrawRectSolid(16.0f + dx_fg, 16.0f, 0.96f, 368.0f, 52.0f, C2D_Color32(0, 195, 165, 255));
        C2D_DrawRectSolid(18.0f + dx_fg, 18.0f, 0.97f, 364.0f, 48.0f, C2D_Color32(10, 32, 40, 245));
        char ring_top[72];
        snprintf(ring_top, sizeof(ring_top), "INCOMING CALL: %.32s", g_bt_bridge.caller_id);
        draw_label(28.0f + dx_fg, 22.0f, 0.98f, 0.40f, C2D_Color32(120, 255, 220, 255), ring_top);
        draw_label(28.0f + dx_fg, 44.0f, 0.98f, 0.32f, C2D_Color32(255, 255, 255, 255), "[A] ANSWER CALL      [B] DECLINE");
    } else if (bt_bridge_is_in_call()) {
        C2D_DrawRectSolid(16.0f + dx_fg, 16.0f, 0.96f, 368.0f, 34.0f, C2D_Color32(14, 130, 105, 240));
        uint16_t sec = g_bt_bridge.call_duration_sec;
        char act_top[84];
        snprintf(act_top, sizeof(act_top), "%s %u:%02u | %.16s | MIC:%s[Y]%s",
                 (g_bt_bridge.call_state == BT_CALL_DIALING) ? "DIAL" : "CALL",
                 (unsigned)(sec / 60), (unsigned)(sec % 60),
                 g_bt_bridge.caller_id,
                 bt_bridge_get_mic_short_label(bt_bridge_get_mic_mode()),
                 g_bt_bridge.mic_muted ? " [MUTED]" : "");
        draw_label(24.0f + dx_fg, 24.0f, 0.98f, 0.30f, C2D_Color32(255, 255, 255, 255), act_top);
    }

    // 7. 09G Transmission Shift Flare Popup
    if (g_powertrain.shift_analyzer_enabled && g_powertrain.last_flare.warning_active) {
        C2D_DrawRectSolid(50.0f + dx_fg, 168.0f, 0.92f, 300.0f, 22.0f, C2D_Color32(225, 130, 10, 245));
        char flare_msg[72];
        snprintf(flare_msg, sizeof(flare_msg), "09G FLARE: %d->%d (%lu ms lag) N%d%s",
                 g_powertrain.last_flare.gear_from, g_powertrain.last_flare.gear_to,
                 (unsigned long)g_powertrain.last_flare.duration_ms,
                 g_powertrain.last_flare.solenoid_warning, fl_tag);
        draw_label(60.0f + dx_fg, 171.0f, 0.95f, 0.34f, C2D_Color32(255, 255, 255, 255), flare_msg);
    }

    // 8. Mii Co-Pilot Outside Car (Corner Dashboard Buddy)
    if (g_mii.mode == MII_MODE_OUTSIDE_CAR) {
        mii_copilot_render_top(0, 0, 1.0f);
    }

    // 9. Waze-Style Floating Speed Limit Sign & Overspeed Alert Badge (Pop-Out Foreground)
    float cur_spd_mph = telemetry_get_value(PID_VEHICLE_SPEED, UNITS_IMPERIAL);
    float badge_x = ((g_mii.mode == MII_MODE_OUTSIDE_CAR) ? 285.0f : 344.0f) + dx_fg;
    float badge_y = (next_banner_y > 10.0f) ? 34.0f : 8.0f;
    speed_limit_render_badge(badge_x, badge_y, 0.95f, cur_spd_mph);

    // 10. Navigation Turn Callout Speech & Closed Caption Banner (Accessibility)
    const nav_callout_event_t* callout = nav_get_active_callout();
    if (callout && callout->is_active) {
        float cx = 10.0f + dx_fg;
        float cy = 196.0f;
        float cw = 380.0f;
        float ch = 34.0f;

        u32 c_bg = g_nav.accessibility_high_contrast ? C2D_Color32(12, 16, 26, 250) : C2D_Color32(20, 26, 40, 240);
        u32 c_border = (callout->active_type == NAV_CALLOUT_5SEC_BRAKE_PREP ||
                        callout->active_type == NAV_CALLOUT_CAMERA_ALERT ||
                        callout->active_type == NAV_CALLOUT_OVERSPEED_ALERT) ?
                       C2D_Color32(255, 60, 40, 255) :
                       (g_nav.accessibility_high_contrast ? C2D_Color32(255, 215, 0, 255) : C2D_Color32(0, 220, 255, 255));

        // Border & Background box
        C2D_DrawRectSolid(cx - 2.0f, cy - 2.0f, 0.94f, cw + 4.0f, ch + 4.0f, c_border);
        C2D_DrawRectSolid(cx, cy, 0.95f, cw, ch, c_bg);

        // Icon badge
        const char* type_tag = "[NAV]";
        if (callout->active_type == NAV_CALLOUT_POST_INSTRUCTION) type_tag = "[VOICE: NEXT]";
        else if (callout->active_type == NAV_CALLOUT_2MILE_ADVANCE) type_tag = "[VOICE: 2-MILE]";
        else if (callout->active_type == NAV_CALLOUT_5SEC_BRAKE_PREP) type_tag = "[APPROACH: 5s]";
        else if (callout->active_type == NAV_CALLOUT_CAMERA_ALERT) type_tag = "[CAMERA ALERT]";
        else if (callout->active_type == NAV_CALLOUT_OVERSPEED_ALERT) type_tag = "[OVERSPEED ALERT]";

        draw_label(cx + 8.0f, cy + 3.0f, 0.96f, 0.32f, c_border, type_tag);
        draw_label(cx + 135.0f, cy + 3.0f, 0.96f, 0.30f, c_border,
                   cfg->driver_alerts_front_left_only ? "[AUDIO: FL]" : "[AUDIO: STEREO]");
        draw_label(cx + 8.0f, cy + 16.0f, 0.96f, 0.40f, C2D_Color32(255, 255, 255, 255), callout->text);
    }

    // 10b. Active Power Saver & Parked Deep Sleep HUD Status Pill
    if (g_power.parked_deep_sleep_active) {
        C2D_DrawRectSolid(6.0f + dx_fg, 4.0f, 0.96f, 134.0f, 13.0f, C2D_Color32(95, 55, 15, 235));
        draw_label(10.0f + dx_fg, 5.0f, 0.97f, 0.24f, C2D_Color32(255, 220, 120, 255), "PARKED SLEEP: 5 FPS");
    } else if (g_power.power_saver_active) {
        C2D_DrawRectSolid(6.0f + dx_fg, 4.0f, 0.96f, 124.0f, 13.0f, C2D_Color32(15, 110, 55, 225));
        char ps_tag[32];
        snprintf(ps_tag, sizeof(ps_tag), "PWR %d%% (%s)", g_power.battery_pct_est, power_get_fps_limit_name());
        draw_label(10.0f + dx_fg, 5.0f, 0.97f, 0.24f, C2D_Color32(180, 255, 200, 255), ps_tag);
    }

    // 11. Night Anti-Glare Tint Veil (Adaptive LCD Brightness + Solar/Headlights)
    uint8_t dim_a = day_night_get_glare_dim_alpha();
    if (dim_a > 0) {
        C2D_DrawRectSolid(0, 0, 0.99f, 400, 240, C2D_Color32(14, 4, 4, dim_a));
    }
}

// -------------------------------------------------------------
// First-Boot Hardware Profile Selector (Old 3DS vs New 3DS)
// -------------------------------------------------------------
static hw_model_t s_hw_cursor = HW_MODEL_NEW_3DS;
static bool       s_hw_cursor_init = false;

void ui_render_hw_selector_top(void) {
    if (s_text_buf) C2D_TextBufClear(s_text_buf);
    if (!s_hw_cursor_init) {
        s_hw_cursor = g_power.detected_new3ds ? HW_MODEL_NEW_3DS : HW_MODEL_OLD_3DS;
        s_hw_cursor_init = true;
    }

    C2D_DrawRectSolid(0, 0, 0.0f, 400, 240, C2D_Color32(12, 16, 26, 255));
    C2D_DrawRectSolid(0, 0, 0.1f, 400, 32.0f, C2D_Color32(20, 40, 80, 255));
    draw_label(16, 8, 0.5f, 0.44f, C2D_Color32(255, 255, 255, 255), "VW JETTA 3DS v3.2_BLUETOOTH - HW PROFILE");

    char det_buf[80];
    snprintf(det_buf, sizeof(det_buf), "Auto-Detected System: %s",
             g_power.detected_new3ds ? "New 3DS / New 2DS XL (804 MHz Quad)" : "Old 3DS / 2DS (268 MHz Dual)");
    draw_label(18, 42, 0.5f, 0.36f, C2D_Color32(0, 225, 255, 255), det_buf);

    // Left Summary Card: Old 3DS (60FPS Optimization Profile)
    u32 o_brd = (s_hw_cursor == HW_MODEL_OLD_3DS) ? C2D_Color32(255, 200, 30, 255) : C2D_Color32(55, 70, 95, 255);
    C2D_DrawRectSolid(16, 70, 0.18f, 178, 126, o_brd);
    C2D_DrawRectSolid(18, 72, 0.20f, 174, 122, C2D_Color32(22, 28, 42, 255));
    draw_label(26, 78, 0.5f, 0.38f, C2D_Color32(255, 220, 80, 255), "OLD 3DS / 2DS (60FPS)");
    draw_label(26, 102, 0.5f, 0.28f, C2D_Color32(220, 230, 245, 255), "- 2D Mode (Single Eye Render)");
    draw_label(26, 118, 0.5f, 0.28f, C2D_Color32(220, 230, 245, 255), "- 3D Map, Mii & Synth OFF by def");
    draw_label(26, 134, 0.5f, 0.28f, C2D_Color32(220, 230, 245, 255), "- Bottom Touch @ 30Hz Idle");
    draw_label(26, 154, 0.5f, 0.28f, C2D_Color32(100, 245, 160, 255), "Keeps Nav, Callouts & FL Alerts");

    // Right Summary Card: New 3DS (Full Spec Profile)
    u32 n_brd = (s_hw_cursor == HW_MODEL_NEW_3DS) ? C2D_Color32(0, 220, 255, 255) : C2D_Color32(55, 70, 95, 255);
    C2D_DrawRectSolid(206, 70, 0.18f, 178, 126, n_brd);
    C2D_DrawRectSolid(208, 72, 0.20f, 174, 122, C2D_Color32(22, 28, 42, 255));
    draw_label(216, 78, 0.5f, 0.38f, C2D_Color32(0, 225, 255, 255), "NEW 3DS / XL (FULL)");
    draw_label(216, 102, 0.5f, 0.28f, C2D_Color32(220, 230, 245, 255), "- 804 MHz Clock + L2 Cache");
    draw_label(216, 118, 0.5f, 0.28f, C2D_Color32(220, 230, 245, 255), "- Stereoscopic 3D Depth Enabled");
    draw_label(216, 134, 0.5f, 0.28f, C2D_Color32(220, 230, 245, 255), "- Full 60FPS Mii, Synth & IMU");
    draw_label(216, 154, 0.5f, 0.28f, C2D_Color32(100, 245, 160, 255), "Switchable anytime in PWR tab");

    draw_label(20, 210, 0.5f, 0.32f, C2D_Color32(180, 195, 215, 255),
               "Tap a hardware card on bottom screen, or D-Pad + (A).");
}

void ui_render_hw_selector_bottom(void) {
    if (s_text_buf) C2D_TextBufClear(s_text_buf);
    if (!s_hw_cursor_init) {
        s_hw_cursor = g_power.detected_new3ds ? HW_MODEL_NEW_3DS : HW_MODEL_OLD_3DS;
        s_hw_cursor_init = true;
    }

    C2D_DrawRectSolid(0, 0, 0.0f, 320, 240, C2D_Color32(16, 20, 30, 255));
    draw_label(14, 14, 0.5f, 0.40f, C2D_Color32(255, 255, 255, 255), "SELECT 3DS HARDWARE MODEL:");

    // Old 3DS Touch Button (X=10, Y=48, W=145, H=118)
    bool o_sel = (s_hw_cursor == HW_MODEL_OLD_3DS);
    C2D_DrawRectSolid(10, 48, 0.18f, 145, 118, o_sel ? C2D_Color32(220, 145, 20, 255) : C2D_Color32(45, 55, 75, 255));
    C2D_DrawRectSolid(13, 51, 0.20f, 139, 112, o_sel ? C2D_Color32(70, 45, 12, 255) : C2D_Color32(28, 35, 50, 255));
    draw_label(24, 64, 0.5f, 0.42f, C2D_Color32(255, 255, 255, 255), "OLD 3DS / 2DS");
    draw_label(24, 92, 0.5f, 0.30f, C2D_Color32(255, 215, 100, 255), "Target: 60 FPS Opt");
    draw_label(24, 112, 0.5f, 0.26f, C2D_Color32(200, 215, 235, 255), "Saves GPU/CPU Budget");
    if (!g_power.detected_new3ds) {
        draw_label(24, 138, 0.5f, 0.28f, C2D_Color32(100, 255, 150, 255), "[DETECTED]");
    }

    // New 3DS Touch Button (X=165, Y=48, W=145, H=118)
    bool n_sel = (s_hw_cursor == HW_MODEL_NEW_3DS);
    C2D_DrawRectSolid(165, 48, 0.18f, 145, 118, n_sel ? C2D_Color32(0, 180, 235, 255) : C2D_Color32(45, 55, 75, 255));
    C2D_DrawRectSolid(168, 51, 0.20f, 139, 112, n_sel ? C2D_Color32(15, 55, 85, 255) : C2D_Color32(28, 35, 50, 255));
    draw_label(180, 64, 0.5f, 0.42f, C2D_Color32(255, 255, 255, 255), "NEW 3DS / XL");
    draw_label(180, 92, 0.5f, 0.30f, C2D_Color32(120, 235, 255, 255), "Full Features Enabled");
    draw_label(180, 112, 0.5f, 0.26f, C2D_Color32(200, 215, 235, 255), "804MHz + 3D Depth");
    if (g_power.detected_new3ds) {
        draw_label(180, 138, 0.5f, 0.28f, C2D_Color32(100, 255, 150, 255), "[DETECTED]");
    }

    // Launch Confirm Bar (X=14, Y=182, W=292, H=40)
    C2D_DrawRectSolid(14, 182, 0.20f, 292, 40, C2D_Color32(25, 145, 85, 255));
    draw_label(48, 193, 0.5f, 0.40f, C2D_Color32(255, 255, 255, 255),
               (s_hw_cursor == HW_MODEL_OLD_3DS) ? "LAUNCH AS OLD 3DS (A)" : "LAUNCH AS NEW 3DS (A)");
}

void ui_handle_hw_selector_input(touchPosition touch, u32 kDown) {
    if (!s_hw_cursor_init) {
        s_hw_cursor = g_power.detected_new3ds ? HW_MODEL_NEW_3DS : HW_MODEL_OLD_3DS;
        s_hw_cursor_init = true;
    }

    if (kDown & (KEY_DLEFT | KEY_DRIGHT)) {
        s_hw_cursor = (s_hw_cursor == HW_MODEL_OLD_3DS) ? HW_MODEL_NEW_3DS : HW_MODEL_OLD_3DS;
    }
    if (kDown & KEY_A) {
        power_select_hw_model(s_hw_cursor);
        return;
    }

    if (kDown & KEY_TOUCH) {
        if (touch.py >= 48 && touch.py <= 166) {
            if (touch.px < 160) {
                power_select_hw_model(HW_MODEL_OLD_3DS);
            } else {
                power_select_hw_model(HW_MODEL_NEW_3DS);
            }
        } else if (touch.py >= 180 && touch.py <= 224) {
            power_select_hw_model(s_hw_cursor);
        }
    }
}

// -------------------------------------------------------------
// D.2 'Gravel GUI' Oversized Tactile Bottom Screen Mode (>= 70x70px Hitboxes)
// -------------------------------------------------------------
static void render_gravel_gui_bottom(const theme_palette_t* pal, layout_config_t* cfg) {
    (void)pal;
    // Giant Top Page Bar (Y=2..38, H=36)
    C2D_DrawRectSolid(2, 2, 0.2f, 84, 36, C2D_Color32(35, 50, 75, 255));
    draw_label(14, 12, 0.5f, 0.42f, C2D_Color32(255, 255, 255, 255), "< PAGE");

    C2D_DrawRectSolid(88, 2, 0.2f, 144, 36, C2D_Color32(190, 95, 15, 255));
    char hdr_buf[36];
    snprintf(hdr_buf, sizeof(hdr_buf), "GRAVEL: %s", controls_get_page_name((int)s_active_tab));
    draw_label(94, 7, 0.5f, 0.32f, C2D_Color32(255, 255, 255, 255), hdr_buf);
    draw_label(108, 22, 0.5f, 0.26f, C2D_Color32(255, 240, 180, 255), "[TAP TO EXIT GRAVEL]");

    C2D_DrawRectSolid(234, 2, 0.2f, 84, 36, C2D_Color32(35, 50, 75, 255));
    draw_label(246, 12, 0.5f, 0.42f, C2D_Color32(255, 255, 255, 255), "PAGE >");

    // 4 Oversized Quadrants (150 x 92 px each for rough gravel driving)
    const char* q_title[4] = { "ACTION 1", "ACTION 2", "ACTION 3", "ACTION 4" };
    char q_sub[4][32] = { "", "", "", "" };
    u32 q_col[4] = {
        C2D_Color32(30, 100, 175, 255),
        C2D_Color32(25, 130, 95, 255),
        C2D_Color32(60, 75, 105, 255),
        C2D_Color32(150, 70, 35, 255)
    };

    switch (s_active_tab) {
        case TAB_GAUGES:
            q_title[0] = "NEXT LAYOUT";
            snprintf(q_sub[0], 32, "%s", layout_get_style_name(cfg->style));
            q_title[1] = "UNITS MPH/KM";
            snprintf(q_sub[1], 32, "%s", (cfg->units == UNITS_IMPERIAL) ? "IMPERIAL" : "METRIC");
            q_title[2] = "SPLIT LEFT";
            snprintf(q_sub[2], 32, "%s", layout_get_split_pane_name(cfg->split_left_pane));
            q_title[3] = "SPLIT RIGHT";
            snprintf(q_sub[3], 32, "%s", layout_get_split_pane_name(cfg->split_right_pane));
            break;

        case TAB_NAVIGATION:
            q_title[0] = g_nav.is_navigating ? "CANCEL ROUTE" : "NAV TO HOME";
            snprintf(q_sub[0], 32, "%s", g_nav.is_navigating ? "ACTIVE ROUTE" : "READY");
            q_title[1] = audio_is_active_playing() ? "MUSIC: PAUSE" : "MUSIC: PLAY";
            snprintf(q_sub[1], 32, "%s", bt_bridge_is_audio_active() ? "BT PHONE CH 3" : (media_bridge_is_spotify_active() ? "SPOTIFY REMOTE" : "JUKEBOX CH 0"));
            q_col[1] = audio_is_active_playing() ? C2D_Color32(190, 120, 10, 255) : C2D_Color32(0, 150, 90, 255);
            q_title[2] = "AUDIO MODE";
            snprintf(q_sub[2], 32, "%s", nav_get_verbosity_name(nav_get_verbosity()));
            q_title[3] = "TURN SPD ADV";
            snprintf(q_sub[3], 32, "%s", nav_is_turn_speed_advisory_enabled() ? "ON" : "OFF");
            break;

        case TAB_JUKEBOX_SYNTH:
            q_title[0] = audio_is_active_playing() ? "PAUSE MUSIC" : "PLAY MUSIC";
            snprintf(q_sub[0], 32, "%s", bt_bridge_is_audio_active() ? "BT PHONE CH 3" : (media_bridge_is_spotify_active() ? "SPOTIFY REMOTE" : "SD WAV CH 0"));
            q_title[1] = "NEXT TRACK";
            snprintf(q_sub[1], 32, ">>|");
            q_title[2] = "PREV TRACK";
            snprintf(q_sub[2], 32, "|<<");
            q_title[3] = "DUCKING [FL]";
            snprintf(q_sub[3], 32, "%s", audio_is_ducking_enabled() ? "ENABLED" : "OFF");
            break;

        case TAB_SAFETY_COACH:
            q_title[0] = "BLACK ICE";
            snprintf(q_sub[0], 32, "%s", env_is_black_ice_enabled() ? "ENABLED" : "OFF");
            q_title[1] = "GRADE / GEAR";
            snprintf(q_sub[1], 32, "REC: %s (%s)", g_env_grade.suggested_gear_str, env_is_grade_advisor_enabled() ? "ON" : "OFF");
            q_title[2] = "CAM RADAR";
            snprintf(q_sub[2], 32, "%s", g_safety.camera_alerts_enabled ? "ON" : "OFF");
            q_title[3] = "DISMISS ALERT";
            snprintf(q_sub[3], 32, "SILENCE BANNER");
            break;

        case TAB_CONTROLS: {
            ctrl_button_id_t cb = (ctrl_button_id_t)g_controls.editor_selected_btn;
            int cp = g_controls.editor_selected_page;
            q_title[0] = "EDIT PAGE >";
            snprintf(q_sub[0], 32, "%s", controls_get_page_name(cp));
            q_title[1] = "NEXT BTN >";
            snprintf(q_sub[1], 32, "%s", controls_get_button_name(cb));
            q_title[2] = "NEXT ACTION >";
            snprintf(q_sub[2], 32, "%s", controls_get_action_name(controls_get_binding(cp, cb)));
            q_title[3] = "SAVE CFG";
            snprintf(q_sub[3], 32, "controls.cfg");
            break;
        }

        default:
            q_title[0] = "NEXT THEME";
            snprintf(q_sub[0], 32, "%s", theme_get_name(theme_get_current()));
            q_title[1] = audio_is_active_playing() ? "PAUSE MUSIC" : "PLAY MUSIC";
            snprintf(q_sub[1], 32, "CROSS CONTROL");
            q_title[2] = "NEXT LAYOUT";
            snprintf(q_sub[2], 32, "%s", layout_get_style_name(cfg->style));
            q_title[3] = "DISMISS ALERT";
            snprintf(q_sub[3], 32, "ALL BANNERS");
            break;
    }

    const float qx[4] = { 6.0f, 164.0f, 6.0f, 164.0f };
    const float qy[4] = { 46.0f, 46.0f, 144.0f, 144.0f };
    for (int i = 0; i < 4; i++) {
        C2D_DrawRectSolid(qx[i] - 1.0f, qy[i] - 1.0f, 0.18f, 152.0f, 94.0f, C2D_Color32(255, 255, 255, 200));
        C2D_DrawRectSolid(qx[i], qy[i], 0.20f, 150.0f, 92.0f, q_col[i]);
        draw_label(qx[i] + 10.0f, qy[i] + 22.0f, 0.55f, 0.42f, C2D_Color32(255, 255, 255, 255), q_title[i]);
        draw_label(qx[i] + 10.0f, qy[i] + 54.0f, 0.55f, 0.30f, C2D_Color32(220, 240, 255, 255), q_sub[i]);
    }
}

// -------------------------------------------------------------
// Bottom Screen Master Render Loop (Pro V2.4)
// -------------------------------------------------------------
void ui_render_bottom_screen(void) {
    if (s_text_buf) C2D_TextBufClear(s_text_buf);
    if (qr_manager_get_state() != QR_VIEW_NONE) {
        qr_manager_render_bottom_screen();
        return;
    }

    const theme_palette_t* pal = theme_get_palette();
    layout_config_t* cfg = layout_get_current();

    C2D_DrawRectSolid(0, 0, 0.0f, 320, 240, C2D_Color32(18, 22, 30, 255));

    // Auto-show Call Overlay when a new BT call arrives or starts
    if (g_bt_bridge.call_state != s_prev_ui_call_state) {
        if (s_prev_ui_call_state == BT_CALL_IDLE && g_bt_bridge.call_state != BT_CALL_IDLE) {
            s_call_hud_minimized = false;
        } else if (g_bt_bridge.call_state == BT_CALL_IDLE) {
            s_call_hud_minimized = false;
        }
        s_prev_ui_call_state = g_bt_bridge.call_state;
    }

    // v3.2_Bluetooth Incoming Call Modal
    if (bt_bridge_is_ringing()) {
        C2D_DrawRectSolid(8, 10, 0.2f, 304, 220, C2D_Color32(12, 24, 34, 255));
        C2D_DrawRectSolid(8, 10, 0.25f, 304, 28, C2D_Color32(0, 155, 130, 255));
        draw_label(18, 17, 0.5f, 0.38f, C2D_Color32(255, 255, 255, 255), "INCOMING BLUETOOTH CALL");
        draw_label(18, 46, 0.5f, 0.30f, C2D_Color32(150, 235, 220, 255), "Caller ID:");
        draw_label(18, 62, 0.5f, 0.50f, C2D_Color32(255, 255, 255, 255), g_bt_bridge.caller_id);

        C2D_DrawRectSolid(14, 96, 0.25f, 292, 24, C2D_Color32(26, 46, 68, 255));
        char mic_pre[48];
        snprintf(mic_pre, sizeof(mic_pre), "Answer Mic: %s  [TAP/Y]", bt_bridge_get_mic_mode_name(bt_bridge_get_mic_mode()));
        draw_label(22, 102, 0.5f, 0.28f, C2D_Color32(170, 235, 255, 255), mic_pre);

        C2D_DrawRectSolid(14, 134, 0.25f, 140, 70, C2D_Color32(18, 155, 80, 255));
        draw_label(34, 160, 0.5f, 0.38f, C2D_Color32(255, 255, 255, 255), "ANSWER (A)");

        C2D_DrawRectSolid(166, 134, 0.25f, 140, 70, C2D_Color32(175, 38, 42, 255));
        draw_label(184, 160, 0.5f, 0.38f, C2D_Color32(255, 255, 255, 255), "DECLINE (B)");
        return;
    }

    // v3.2_Bluetooth Active Call Overlay (with Live Mid-Call Mic A/B/C Switcher)
    if (bt_bridge_is_in_call() && !s_call_hud_minimized) {
        C2D_DrawRectSolid(8, 8, 0.2f, 304, 224, C2D_Color32(14, 22, 34, 255));
        C2D_DrawRectSolid(8, 8, 0.25f, 230, 26, C2D_Color32(14, 128, 102, 255));
        draw_label(16, 14, 0.5f, 0.35f, C2D_Color32(255, 255, 255, 255),
                   (g_bt_bridge.call_state == BT_CALL_DIALING) ? "DIALING BLUETOOTH CALL" : "ACTIVE BLUETOOTH CALL");
        C2D_DrawRectSolid(242, 8, 0.25f, 70, 26, C2D_Color32(45, 58, 78, 255));
        draw_label(254, 14, 0.5f, 0.30f, C2D_Color32(220, 235, 255, 255), "HIDE HUD");

        uint16_t sec = g_bt_bridge.call_duration_sec;
        char cinfo[64];
        snprintf(cinfo, sizeof(cinfo), "%.24s  |  %u:%02u",
                 g_bt_bridge.caller_id, (unsigned)(sec / 60), (unsigned)(sec % 60));
        draw_label(16, 42, 0.5f, 0.40f, C2D_Color32(255, 255, 255, 255), cinfo);

        // Live Mid-Call Mic A / Mic B / Mic C Direct Touch Selector
        bt_mic_mode_t cur_mic = bt_bridge_get_mic_mode();
        const bt_mic_mode_t m_ids[3] = { BT_MIC_3DS, BT_MIC_ESP32_I2S, BT_MIC_PHONE_CTRL };
        const char* m_lbls[3] = { "MIC A: 3DS", "MIC B: I2S", "MIC C: PHN" };
        for (int i = 0; i < 3; i++) {
            float bx = 12.0f + i * 100.0f;
            u32 mc = (cur_mic == m_ids[i]) ? C2D_Color32(18, 155, 92, 255) : C2D_Color32(42, 52, 68, 255);
            C2D_DrawRectSolid(bx, 74.0f, 0.25f, 96.0f, 30.0f, mc);
            draw_label(bx + 8.0f, 82.0f, 0.5f, 0.29f, C2D_Color32(255, 255, 255, 255), m_lbls[i]);
        }
        draw_label(16, 108, 0.5f, 0.26f, C2D_Color32(140, 230, 200, 255),
                   "Tap A/B/C or press [Y] to switch Mic LIVE mid-call");

        // Mute (X) & Hang Up (B)
        u32 mute_c = g_bt_bridge.mic_muted ? C2D_Color32(210, 120, 15, 255) : C2D_Color32(45, 65, 95, 255);
        C2D_DrawRectSolid(12, 126, 0.25f, 142, 48, mute_c);
        draw_label(28, 142, 0.5f, 0.35f, C2D_Color32(255, 255, 255, 255),
                   g_bt_bridge.mic_muted ? "UNMUTE (X)" : "MUTE MIC (X)");

        C2D_DrawRectSolid(166, 126, 0.25f, 142, 48, C2D_Color32(180, 36, 40, 255));
        draw_label(184, 142, 0.5f, 0.35f, C2D_Color32(255, 255, 255, 255), "HANG UP (B)");

        // Call Volume Bar
        C2D_DrawRectSolid(12, 184, 0.25f, 94, 34, C2D_Color32(42, 52, 70, 255));
        draw_label(36, 194, 0.5f, 0.34f, C2D_Color32(255, 255, 255, 255), "VOL -");

        char cv_buf[24];
        snprintf(cv_buf, sizeof(cv_buf), "VOL %d%%", (int)(g_bt_bridge.bt_volume * 100.0f));
        draw_label(128, 194, 0.5f, 0.34f, C2D_Color32(0, 225, 190, 255), cv_buf);

        C2D_DrawRectSolid(214, 184, 0.25f, 94, 34, C2D_Color32(42, 52, 70, 255));
        draw_label(238, 194, 0.5f, 0.34f, C2D_Color32(255, 255, 255, 255), "VOL +");
        return;
    }

    // Automatic 1/4 Battery Prompt Modal (<= 25% remaining)
    if (g_power.low_battery_prompt_active) {
        C2D_DrawRectSolid(10, 14, 0.2f, 300, 212, C2D_Color32(25, 32, 46, 255));
        C2D_DrawRectSolid(10, 14, 0.25f, 300, 26, C2D_Color32(205, 105, 15, 255));
        draw_label(18, 20, 0.5f, 0.36f, C2D_Color32(255, 255, 255, 255), "LOW BATTERY ALERT (<= 1/4 LEFT)");

        char lbm_s[48];
        snprintf(lbm_s, sizeof(lbm_s), "3DS Battery Remaining: ~%d%% (Discharging)", g_power.battery_pct_est);
        draw_label(18, 48, 0.5f, 0.32f, C2D_Color32(255, 220, 80, 255), lbm_s);

        draw_label(18, 70, 0.5f, 0.28f, C2D_Color32(220, 235, 250, 255), "Enable Persistent Power Saver Mode?");
        draw_label(18, 86, 0.5f, 0.26f, C2D_Color32(160, 245, 190, 255), "KEEPS: Navigation, Turn Callouts, Cameras & Speed");
        draw_label(18, 102, 0.5f, 0.26f, C2D_Color32(200, 210, 225, 255), "PAUSES: BG Diags, 3D Depth, Mii, Synth & IMU");
        draw_label(18, 118, 0.5f, 0.25f, C2D_Color32(180, 200, 230, 255), "(1-Tap Power Saver OFF reverts all settings back)");

        C2D_DrawRectSolid(14, 140, 0.25f, 140, 56, C2D_Color32(20, 145, 75, 255));
        draw_label(26, 158, 0.5f, 0.36f, C2D_Color32(255, 255, 255, 255), "ENABLE (A)");

        C2D_DrawRectSolid(166, 140, 0.25f, 140, 56, C2D_Color32(130, 45, 45, 255));
        draw_label(186, 158, 0.5f, 0.36f, C2D_Color32(255, 255, 255, 255), "DISMISS (B)");
        return;
    }

    // Pro V3.1 #4 Automatic Stealth Night Mode Prompt Modal (Time + Sunset + Headlights)
    if (g_day_night.stealth_prompt_active) {
        C2D_DrawRectSolid(10, 14, 0.2f, 300, 212, C2D_Color32(20, 14, 18, 255));
        C2D_DrawRectSolid(10, 14, 0.25f, 300, 26, C2D_Color32(150, 24, 34, 255));
        draw_label(18, 20, 0.5f, 0.36f, C2D_Color32(255, 255, 255, 255), "STEALTH NIGHT BLACKOUT PROMPT");

        char st_rsn[56];
        snprintf(st_rsn, sizeof(st_rsn), "Trigger Detected: %s", g_day_night.stealth_prompt_reason);
        draw_label(18, 52, 0.5f, 0.34f, C2D_Color32(255, 190, 120, 255), st_rsn);
        draw_label(18, 78, 0.5f, 0.29f, C2D_Color32(230, 230, 240, 255), "Switch top display to pure-black minimalist speedo?");
        draw_label(18, 96, 0.5f, 0.26f, C2D_Color32(190, 180, 190, 255), "Zero windshield glare; critical alerts still pop up.");

        C2D_DrawRectSolid(14, 140, 0.25f, 140, 56, C2D_Color32(150, 28, 36, 255));
        draw_label(22, 158, 0.5f, 0.34f, C2D_Color32(255, 255, 255, 255), "STEALTH (A)");

        C2D_DrawRectSolid(166, 140, 0.25f, 140, 56, C2D_Color32(60, 68, 84, 255));
        draw_label(186, 158, 0.5f, 0.34f, C2D_Color32(255, 255, 255, 255), "DISMISS (B)");
        return;
    }

    // V3.15 Opt-In Startup Trip Selector Modal (On Engine Fire-Up or Manual Pick Trip)
    if (trip_summary_is_startup_prompt_active()) {
        C2D_DrawRectSolid(10, 12, 0.2f, 300, 214, C2D_Color32(14, 22, 34, 255));
        C2D_DrawRectSolid(10, 12, 0.25f, 300, 26, C2D_Color32(10, 125, 175, 255));
        draw_label(18, 18, 0.5f, 0.36f, C2D_Color32(255, 255, 255, 255), "SELECT TRIP FOR THIS DRIVE");
        draw_label(18, 44, 0.5f, 0.28f, C2D_Color32(185, 225, 255, 255), "Resets fuel/trip stats & tags Maps Pin on shutdown:");

        C2D_DrawRectSolid(14, 72, 0.25f, 140, 54, C2D_Color32(20, 115, 165, 255));
        draw_label(36, 91, 0.5f, 0.34f, C2D_Color32(255, 255, 255, 255), "1. COMMUTE");

        C2D_DrawRectSolid(166, 72, 0.25f, 140, 54, C2D_Color32(15, 135, 105, 255));
        draw_label(188, 91, 0.5f, 0.34f, C2D_Color32(255, 255, 255, 255), "2. ERRANDS");

        C2D_DrawRectSolid(14, 134, 0.25f, 140, 54, C2D_Color32(115, 80, 175, 255));
        draw_label(30, 153, 0.5f, 0.34f, C2D_Color32(255, 255, 255, 255), "3. ROAD TRIP");

        C2D_DrawRectSolid(166, 134, 0.25f, 140, 54, C2D_Color32(185, 55, 45, 255));
        draw_label(178, 153, 0.5f, 0.34f, C2D_Color32(255, 255, 255, 255), "4. SPORT / FUN");

        C2D_DrawRectSolid(14, 194, 0.25f, 292, 26, C2D_Color32(55, 62, 78, 255));
        draw_label(94, 200, 0.5f, 0.30f, C2D_Color32(230, 235, 245, 255), "SKIP / DISMISS (B)");
        return;
    }

    // D.2 Oversized Gravel GUI Option
    if (cfg->gravel_gui_enabled) {
        render_gravel_gui_bottom(pal, cfg);
        return;
    }

    // 11 Navigation Tabs across top of bottom screen
    const char* tab_names[TAB_COUNT] = {
        "GAUG", "NAV", "AUD", "SAFE", "MII", "SVC", "SCL", "STY", "CTRL", "QR", "PWR"
    };
    float tab_w = 320.0f / (float)TAB_COUNT;

    for (int i = 0; i < TAB_COUNT; i++) {
        float tx = i * tab_w;
        u32 tab_bg = (i == (int)s_active_tab) ? C2D_Color32(45, 55, 75, 255) : C2D_Color32(25, 30, 42, 255);
        if (i == TAB_POWER && g_power.power_saver_active) {
            tab_bg = (i == (int)s_active_tab) ? C2D_Color32(25, 135, 75, 255) : C2D_Color32(18, 90, 50, 255);
        }
        C2D_DrawRectSolid(tx, 0, 0.2f, tab_w - 1.0f, 26.0f, tab_bg);
        u32 text_col = (i == (int)s_active_tab) ? C2D_Color32(255, 255, 255, 255) : C2D_Color32(140, 150, 170, 255);
        draw_label(tx + 2.0f, 7.0f, 0.5f, 0.23f, text_col, tab_names[i]);
    }

    switch (s_active_tab) {
        // TAB 0: GAUGES
        case TAB_GAUGES: {
            C2D_DrawRectSolid(10, 28, 0.2f, 300, 22.0f, C2D_Color32(35, 42, 56, 255));
            char l_str[64];
            snprintf(l_str, sizeof(l_str), "Layout: %s  [TAP TO CYCLE]", layout_get_style_name(cfg->style));
            draw_label(16, 32, 0.5f, 0.32f, C2D_Color32(255, 255, 255, 255), l_str);

            C2D_DrawRectSolid(10, 52, 0.2f, 146, 22.0f, C2D_Color32(35, 42, 56, 255));
            draw_label(16, 56, 0.5f, 0.32f, C2D_Color32(255, 255, 255, 255),
                       (cfg->units == UNITS_IMPERIAL) ? "Units: IMPERIAL" : "Units: METRIC");

            C2D_DrawRectSolid(164, 52, 0.2f, 146, 22.0f, C2D_Color32(35, 42, 56, 255));
            draw_label(172, 56, 0.5f, 0.32f, C2D_Color32(0, 230, 100, 255), "CAN 500k + GPS 50Hz");

            // Live PIDs & Diagnostics Status Box (Y=76, H=66)
            C2D_DrawRectSolid(10, 76, 0.2f, 300, 66.0f, C2D_Color32(25, 32, 45, 255));
            char p1[64], p2[64], p3[64], p4[64];
            snprintf(p1, sizeof(p1), "07K COOL: %.0f%s | OIL: %.0f%s | VAC: %.1f inHg (%s)",
                     telemetry_get_value(PID_COOLANT_TEMP, cfg->units), telemetry_get_unit(PID_COOLANT_TEMP, cfg->units),
                     telemetry_get_value(PID_OIL_TEMP, cfg->units), telemetry_get_unit(PID_OIL_TEMP, cfg->units),
                     g_powertrain.idle_vacuum_inhg,
                     g_powertrain.carbon_buildup_flag ? "CARBON!" : "CLEAN");

            snprintf(p2, sizeof(p2), "09G ATF: %.0f%s | TCC: %s | FLARE: %s",
                     telemetry_get_value(PID_ATF_TEMP, cfg->units), telemetry_get_unit(PID_ATF_TEMP, cfg->units),
                     (g_telemetry.values[PID_TCC_LOCKUP_STATE] == 2) ? "LOCKED" : "OPEN",
                     g_powertrain.last_flare.warning_active ? "WARN" : "NORMAL");

            snprintf(p3, sizeof(p3), "BRAKE ROTOR: %.0f%s | EFF: %.0f%% (%s)",
                     (cfg->units == UNITS_IMPERIAL) ? g_brake_thermal.rotor_temp_f : g_brake_thermal.rotor_temp_c,
                     (cfg->units == UNITS_IMPERIAL) ? "F" : "C",
                     g_brake_thermal.decel_efficiency_pct,
                     g_brake_thermal.fade_alert ? "FADE!" : "OPTIMAL");

            snprintf(p4, sizeof(p4), "OCTANE: %d AKI (KNOCK: %.1f deg) | VOLT: %.1fV",
                     (int)g_powertrain.estimated_octane_rating,
                     g_powertrain.global_knock_retard_deg,
                     telemetry_get_value(PID_ECU_VOLTAGE, cfg->units));

            draw_label(16, 80, 0.5f, 0.28f, pal->text_primary, p1);
            draw_label(16, 95, 0.5f, 0.28f, pal->needle_color, p2);
            draw_label(16, 110, 0.5f, 0.28f, g_brake_thermal.fade_alert ? pal->redline_color : C2D_Color32(0, 220, 180, 255), p3);
            draw_label(16, 125, 0.5f, 0.28f, pal->text_secondary, p4);

            // 4 Powertrain Diagnostic Toggles (Y=146 & Y=174)
            u32 b1 = g_powertrain.shift_analyzer_enabled ? C2D_Color32(0, 140, 90, 255) : C2D_Color32(45, 50, 60, 255);
            C2D_DrawRectSolid(10, 146, 0.2f, 146, 24.0f, b1);
            draw_label(16, 151, 0.5f, 0.29f, C2D_Color32(255, 255, 255, 255),
                       g_powertrain.shift_analyzer_enabled ? "09G Flare: ON" : "09G Flare: OFF");

            u32 b2 = g_powertrain.carbon_check_enabled ? C2D_Color32(0, 140, 90, 255) : C2D_Color32(45, 50, 60, 255);
            C2D_DrawRectSolid(164, 146, 0.2f, 146, 24.0f, b2);
            draw_label(170, 151, 0.5f, 0.29f, C2D_Color32(255, 255, 255, 255),
                       g_powertrain.carbon_check_enabled ? "07K Carbon: ON" : "07K Carbon: OFF");

            u32 b3 = g_powertrain.octane_meter_enabled ? C2D_Color32(0, 140, 90, 255) : C2D_Color32(45, 50, 60, 255);
            C2D_DrawRectSolid(10, 174, 0.2f, 146, 24.0f, b3);
            draw_label(16, 179, 0.5f, 0.29f, C2D_Color32(255, 255, 255, 255),
                       g_powertrain.octane_meter_enabled ? "Octane Meter: ON" : "Octane Meter: OFF");

            u32 b4 = g_powertrain.cold_protection_enabled ? C2D_Color32(0, 140, 90, 255) : C2D_Color32(45, 50, 60, 255);
            C2D_DrawRectSolid(164, 174, 0.2f, 146, 24.0f, b4);
            draw_label(170, 179, 0.5f, 0.29f, C2D_Color32(255, 255, 255, 255),
                       g_powertrain.cold_protection_enabled ? "Cold Protect: ON" : "Cold Protect: OFF");

            // Row 5 (Y=202): Brake Thermal (Left) + Battery & Alternator Health Monitor (Right)
            u32 b5 = g_brake_thermal.enabled ? C2D_Color32(0, 120, 150, 255) : C2D_Color32(45, 50, 60, 255);
            C2D_DrawRectSolid(10, 202, 0.2f, 146, 24.0f, b5);
            draw_label(16, 207, 0.5f, 0.28f, C2D_Color32(255, 255, 255, 255),
                       g_brake_thermal.enabled ? "Brake Therm: ON" : "Brake Therm: OFF");

            u32 b6 = g_battery_monitor.enabled ? C2D_Color32(0, 145, 95, 255) : C2D_Color32(45, 50, 60, 255);
            C2D_DrawRectSolid(164, 202, 0.2f, 146, 24.0f, b6);
            char bm_str[40];
            if (g_battery_monitor.enabled) {
                snprintf(bm_str, sizeof(bm_str), "Batt %.1fV (%d%%)",
                         g_battery_monitor.current_voltage_v, g_battery_monitor.cca_health_pct);
            } else {
                snprintf(bm_str, sizeof(bm_str), "Batt/Alt: OFF");
            }
            draw_label(170, 207, 0.5f, 0.28f, C2D_Color32(255, 255, 255, 255), bm_str);
            break;
        }

        // TAB 1: NAVIGATION
        case TAB_NAVIGATION: {
            draw_label(12, 32, 0.5f, 0.42f, C2D_Color32(255, 255, 255, 255), "OFFLINE SAT-NAV & ADDRESSES:");

            static nav_search_result_t s_results[3];
            static int s_count = 0;
            if (s_count == 0) s_count = nav_search_address_offline("", s_results, 3);

            // Offline Destination Search Result (1 entry, compact)
            C2D_DrawRectSolid(10, 48, 0.2f, 300, 22.0f, C2D_Color32(35, 45, 65, 255));
            draw_label(18, 50.0f, 0.5f, 0.33f, C2D_Color32(0, 220, 255, 255), s_results[0].title);
            draw_label(18, 59.0f, 0.5f, 0.26f, pal->text_secondary, s_results[0].address_full);

            // Route Action Buttons (Y = 74)
            C2D_DrawRectSolid(10, 74, 0.2f, 145, 20.0f, g_nav.is_navigating ? C2D_Color32(200, 40, 40, 255) : C2D_Color32(30, 130, 220, 255));
            draw_label(25, 78, 0.5f, 0.30f, C2D_Color32(255, 255, 255, 255), g_nav.is_navigating ? "CANCEL ROUTE" : "NAV TO HOME");

            // Hotspot OTA Update Button (Y = 74)
            C2D_DrawRectSolid(165, 74, 0.2f, 145, 20.0f, C2D_Color32(50, 150, 75, 255));
            draw_label(175, 78, 0.5f, 0.29f, C2D_Color32(255, 255, 255, 255), "HOTSPOT OTA MAPS");

            // Waze-Style Speed Limit Override (Y = 98)
            C2D_DrawRectSolid(10, 98, 0.2f, 300, 20.0f, C2D_Color32(35, 45, 65, 255));
            char sl_str[64];
            if (g_speed_limit.source_mode == SPEED_LIMIT_SOURCE_AUTO) {
                snprintf(sl_str, sizeof(sl_str), "Speed Limit: AUTO (%d MPH) [CYCLE]", g_speed_limit.posted_limit_mph);
            } else {
                snprintf(sl_str, sizeof(sl_str), "Speed Limit: MANUAL %d MPH [CYCLE]", g_speed_limit.posted_limit_mph);
            }
            draw_label(18, 102, 0.5f, 0.29f, C2D_Color32(255, 255, 255, 255), sl_str);

            // Row: Audio Verbosity (5 Modes) (x=10, w=146) + Turn Speed Advisory Toggle (x=164, w=146) (Y = 122)
            u32 verb_col = (nav_get_verbosity() == NAV_VERBOSITY_ALERTS_ONLY) ?
                           C2D_Color32(180, 80, 20, 255) :
                           ((nav_get_verbosity() == NAV_VERBOSITY_MUTED) ?
                            C2D_Color32(60, 65, 75, 255) : C2D_Color32(0, 130, 200, 255));
            C2D_DrawRectSolid(10, 122, 0.2f, 146, 20.0f, verb_col);
            char verb_str[64];
            snprintf(verb_str, sizeof(verb_str), "Audio: %s", nav_get_verbosity_name(nav_get_verbosity()));
            draw_label(16, 126, 0.5f, 0.27f, C2D_Color32(255, 255, 255, 255), verb_str);

            u32 tsa_col = nav_is_turn_speed_advisory_enabled() ?
                          C2D_Color32(0, 140, 95, 255) : C2D_Color32(45, 50, 65, 255);
            C2D_DrawRectSolid(164, 122, 0.2f, 146, 20.0f, tsa_col);
            char tsa_str[64];
            snprintf(tsa_str, sizeof(tsa_str), "Turn Spd Adv: %s", nav_is_turn_speed_advisory_enabled() ? "ON" : "OFF");
            draw_label(170, 126, 0.5f, 0.27f, C2D_Color32(255, 255, 255, 255), tsa_str);

            // Row: Corner Entry Speed Advisory (x=10, w=146) + Voice Prompts (x=164, w=146) (Y = 146)
            u32 crv_col = g_nav.corner_advisory_enabled ? C2D_Color32(0, 140, 95, 255) : C2D_Color32(45, 50, 65, 255);
            C2D_DrawRectSolid(10, 146, 0.2f, 146, 20.0f, crv_col);
            draw_label(16, 150, 0.5f, 0.28f, C2D_Color32(255, 255, 255, 255),
                       g_nav.corner_advisory_enabled ? "Corner Adv: ON" : "Corner Adv: OFF");

            u32 vc_col = g_nav.voice_prompts_enabled ? C2D_Color32(0, 130, 200, 255) : C2D_Color32(45, 50, 65, 255);
            C2D_DrawRectSolid(164, 146, 0.2f, 146, 20.0f, vc_col);
            draw_label(170, 150, 0.5f, 0.28f, C2D_Color32(255, 255, 255, 255),
                       g_nav.voice_prompts_enabled ? "Voice Prompts: ON" : "Voice Prompts: OFF");

            // Row: High-Contrast Accessibility Mode Toggle (Y = 170)
            u32 acc_col = g_nav.accessibility_high_contrast ? C2D_Color32(180, 140, 0, 255) : C2D_Color32(45, 50, 65, 255);
            C2D_DrawRectSolid(10, 170, 0.2f, 300, 20.0f, acc_col);
            char acc_str[64];
            snprintf(acc_str, sizeof(acc_str), "Accessibility High Contrast: %s [TAP TO TOGGLE]",
                     g_nav.accessibility_high_contrast ? "ENABLED" : "STANDARD");
            draw_label(18, 174, 0.5f, 0.28f, C2D_Color32(255, 255, 255, 255), acc_str);

            // Row: 3D Map Camera | Speed Auto-Zoom | Dead-Reckoning (Y = 194, H = 20)
            u32 c3d = nav_is_perspective_3d_map_enabled() ? C2D_Color32(0, 130, 210, 255) : C2D_Color32(45, 50, 65, 255);
            C2D_DrawRectSolid(10, 194, 0.2f, 96, 20.0f, c3d);
            draw_label(14, 198, 0.5f, 0.26f, C2D_Color32(255, 255, 255, 255),
                       nav_is_perspective_3d_map_enabled() ? "3D Cam: ON" : "3D Cam: 2D");

            u32 caz = nav_is_speed_auto_zoom_enabled() ? C2D_Color32(0, 140, 95, 255) : C2D_Color32(45, 50, 65, 255);
            C2D_DrawRectSolid(112, 194, 0.2f, 96, 20.0f, caz);
            draw_label(116, 198, 0.5f, 0.26f, C2D_Color32(255, 255, 255, 255),
                       nav_is_speed_auto_zoom_enabled() ? "AutoZoom:ON" : "AutoZoom:OFF");

            u32 cdr = dead_reckoning_is_enabled() ?
                      (g_dead_reckoning.dr_active ? C2D_Color32(215, 130, 15, 255) : C2D_Color32(0, 135, 135, 255)) :
                      C2D_Color32(45, 50, 65, 255);
            C2D_DrawRectSolid(214, 194, 0.2f, 96, 20.0f, cdr);
            draw_label(218, 198, 0.5f, 0.26f, C2D_Color32(255, 255, 255, 255),
                       dead_reckoning_is_enabled() ? (g_dead_reckoning.dr_active ? "DR: ACTIVE" : "DeadReck:ON") : "DeadReck:OFF");

            char road_str[72];
            snprintf(road_str, sizeof(road_str), "Road: %s | %s", g_speed_limit.road_name,
                     dead_reckoning_is_enabled() ? g_dead_reckoning.status_str : g_nav.ota_status);
            draw_label(12, 217, 0.5f, 0.25f, pal->text_secondary, road_str);
            break;
        }

        // TAB 2: AUDIO, BT PHONE (v3.2), CONNECTED MEDIA (V3.0) & SOUND SYNTHESIZER
        case TAB_JUKEBOX_SYNTH: {
            bool bt = bt_bridge_is_audio_active();
            bool sp = !bt && media_bridge_is_spotify_active();
            bool playing = audio_is_active_playing();

            // Header + Source Cycle Button (AUTO / SPOTIFY / SD LOCAL / BT PHONE)
            const char* hdr_tag = bt ? "[BT PHONE AUX]" : (sp ? "[SPOTIFY REMOTE]" : "[SD JUKEBOX CH 0]");
            u32 hdr_col = bt ? C2D_Color32(0, 225, 190, 255) :
                         (sp ? C2D_Color32(30, 215, 96, 255) : C2D_Color32(0, 220, 255, 255));
            draw_label(10, 25, 0.5f, 0.33f, hdr_col, hdr_tag);

            C2D_DrawRectSolid(216, 24, 0.2f, 94, 15.0f, C2D_Color32(35, 50, 75, 255));
            char src_btn[24];
            snprintf(src_btn, sizeof(src_btn), "Src:%s", media_bridge_get_source_mode_name());
            draw_label(220, 26, 0.5f, 0.26f, C2D_Color32(255, 255, 255, 255), src_btn);

            char trk_str[68];
            snprintf(trk_str, sizeof(trk_str), "%.28s - %.24s", audio_get_display_title(), audio_get_display_artist());
            draw_label(10, 38, 0.5f, 0.30f, pal->needle_color, trk_str);

            // Row 1 (y=50..69): Prev, Play/Pause, Next + Smart Audio Ducking Toggle
            C2D_DrawRectSolid(10, 50, 0.2f, 54, 19.0f, C2D_Color32(40, 50, 70, 255));
            draw_label(22, 53, 0.5f, 0.32f, C2D_Color32(255, 255, 255, 255), "|<<");

            u32 pcol = playing ? C2D_Color32(220, 140, 0, 255) : C2D_Color32(0, 180, 100, 255);
            C2D_DrawRectSolid(70, 50, 0.2f, 74, 19.0f, pcol);
            draw_label(84, 53, 0.5f, 0.32f, C2D_Color32(255, 255, 255, 255), playing ? "PAUSE" : "PLAY");

            C2D_DrawRectSolid(150, 50, 0.2f, 54, 19.0f, C2D_Color32(40, 50, 70, 255));
            draw_label(164, 53, 0.5f, 0.32f, C2D_Color32(255, 255, 255, 255), ">>|");

            u32 d_col = audio_is_ducking_enabled() ? C2D_Color32(0, 150, 110, 255) : C2D_Color32(50, 55, 70, 255);
            C2D_DrawRectSolid(212, 50, 0.2f, 98, 19.0f, d_col);
            draw_label(218, 53, 0.5f, 0.26f, C2D_Color32(255, 255, 255, 255),
                       audio_is_ducking_enabled() ? "Ducking: ON" : "Ducking: OFF");

            // Row 2 (y=71..90): Pro V3.0 Connected Media Opt-In Controls (BOTH OFF BY DEFAULT)
            u32 rx_col = media_bridge_is_music_receiver_enabled() ? C2D_Color32(0, 140, 190, 255) : C2D_Color32(45, 50, 62, 255);
            C2D_DrawRectSolid(10, 71, 0.2f, 102, 19.0f, rx_col);
            draw_label(14, 74, 0.5f, 0.26f, C2D_Color32(255, 255, 255, 255),
                       media_bridge_is_music_receiver_enabled() ? "SD Drop: ON" : "SD Drop: OFF");

            u32 sp_col = media_bridge_is_spotify_remote_enabled() ? C2D_Color32(24, 150, 68, 255) : C2D_Color32(45, 50, 62, 255);
            C2D_DrawRectSolid(116, 71, 0.2f, 102, 19.0f, sp_col);
            draw_label(121, 74, 0.5f, 0.26f, C2D_Color32(255, 255, 255, 255),
                       media_bridge_is_spotify_remote_enabled() ? "Spotify: ON" : "Spotify: OFF");

            C2D_DrawRectSolid(222, 71, 0.2f, 88, 19.0f, C2D_Color32(40, 55, 80, 255));
            draw_label(230, 74, 0.5f, 0.26f, C2D_Color32(255, 255, 255, 255), "Rescan SD");

            // Row 2b (y=92..111): v3.2_Bluetooth Phone Audio, Calls, Mic A/B/C & Redial (OPT-IN OFF DEFAULT)
            u32 bta_col = bt_bridge_is_audio_enabled() ? C2D_Color32(0, 150, 130, 255) : C2D_Color32(45, 50, 62, 255);
            C2D_DrawRectSolid(10, 92, 0.2f, 74, 19.0f, bta_col);
            draw_label(13, 95, 0.5f, 0.24f, C2D_Color32(255, 255, 255, 255),
                       bt_bridge_is_audio_enabled() ? "BT Aud:ON" : "BT Aud:OFF");

            u32 btc_col = bt_bridge_is_calls_enabled() ? C2D_Color32(0, 145, 165, 255) : C2D_Color32(45, 50, 62, 255);
            C2D_DrawRectSolid(87, 92, 0.2f, 74, 19.0f, btc_col);
            draw_label(90, 95, 0.5f, 0.24f, C2D_Color32(255, 255, 255, 255),
                       bt_bridge_is_calls_enabled() ? "BT Cal:ON" : "BT Cal:OFF");

            C2D_DrawRectSolid(164, 92, 0.2f, 90, 19.0f, C2D_Color32(34, 62, 86, 255));
            char mic_b[24];
            snprintf(mic_b, sizeof(mic_b), "Mic:%s", bt_bridge_get_mic_short_label(bt_bridge_get_mic_mode()));
            draw_label(168, 95, 0.5f, 0.24f, C2D_Color32(160, 240, 255, 255), mic_b);

            C2D_DrawRectSolid(257, 92, 0.2f, 53, 19.0f, C2D_Color32(60, 48, 82, 255));
            draw_label(262, 95, 0.5f, 0.24f, C2D_Color32(255, 255, 255, 255), "Redial");

            // Live BT / Media Bridge Status
            bool bt_active_cfg = (g_bt_bridge.bt_audio_enabled || g_bt_bridge.bt_calls_enabled);
            draw_label(10, 113, 0.5f, 0.25f,
                       g_media_bridge.upload_in_progress ? C2D_Color32(0, 230, 255, 255) : C2D_Color32(160, 215, 240, 255),
                       (bt_active_cfg && !g_media_bridge.upload_in_progress) ? g_bt_bridge.status_str : g_media_bridge.status_str);

            // Row 3 (y=126..144): Sound Synthesizer Master & Tone Profile
            u32 m_col = g_synth.enabled ? C2D_Color32(0, 180, 100, 255) : C2D_Color32(60, 65, 80, 255);
            C2D_DrawRectSolid(10, 126, 0.2f, 96, 18.0f, m_col);
            draw_label(16, 129, 0.5f, 0.28f, C2D_Color32(255, 255, 255, 255), g_synth.enabled ? "SYNTH: ON" : "SYNTH: OFF");

            C2D_DrawRectSolid(114, 126, 0.2f, 196, 18.0f, C2D_Color32(40, 50, 70, 255));
            char t_str[48];
            snprintf(t_str, sizeof(t_str), "Tone: %s", synth_get_tone_name(g_synth.tone_mode));
            draw_label(120, 129, 0.5f, 0.28f, C2D_Color32(255, 255, 255, 255), t_str);

            // 6 Layer Toggles Grid (3 rows x 2 columns, y=147..205)
            const struct { bool active; const char* label; } s_synth_btns[6] = {
                { g_synth.layer_turbo_bov,         "Turbo + BOV" },
                { g_synth.layer_overrun_pops,      "Overrun Pops" },
                { g_synth.layer_upshift_fart,      "09G Shift Braap" },
                { g_synth.layer_wastegate_flutter, "Wastegate Flutter" },
                { g_synth.layer_dogbox_gear_whine, "Dogbox Whine" },
                { g_synth.layer_tire_scrub_squeal, "Tire Squeal" }
            };

            for (int i = 0; i < 6; i++) {
                int col_idx = i % 2;
                int row_idx = i / 2;
                float bx = 10.0f + (col_idx * 155.0f);
                float by = 147.0f + (row_idx * 20.0f);

                u32 bcol = s_synth_btns[i].active ? C2D_Color32(0, 140, 100, 255) : C2D_Color32(45, 50, 60, 255);
                C2D_DrawRectSolid(bx, by, 0.2f, 145.0f, 18.0f, bcol);
                draw_label(bx + 6.0f, by + 2.0f, 0.5f, 0.26f, C2D_Color32(255, 255, 255, 255), s_synth_btns[i].label);
            }

            // Synth Volume (y=210..230)
            draw_label(10, 213, 0.5f, 0.32f, pal->text_secondary, "Synth Volume:");
            C2D_DrawRectSolid(100, 210, 0.2f, 40, 20.0f, C2D_Color32(50, 60, 80, 255));
            draw_label(115, 213, 0.5f, 0.36f, C2D_Color32(255, 255, 255, 255), "-");

            char sv_buf[16];
            snprintf(sv_buf, sizeof(sv_buf), "%.0f%%", g_synth.master_volume * 100.0f);
            draw_label(155, 213, 0.5f, 0.34f, C2D_Color32(0, 220, 255, 255), sv_buf);

            C2D_DrawRectSolid(205, 210, 0.2f, 40, 20.0f, C2D_Color32(50, 60, 80, 255));
            draw_label(220, 213, 0.5f, 0.36f, C2D_Color32(255, 255, 255, 255), "+");
            break;
        }

        // TAB 3: SAFETY & HYPERMILING COACH
        case TAB_SAFETY_COACH: {
            draw_label(10, 28, 0.5f, 0.36f, C2D_Color32(255, 255, 255, 255), "SAFETY, REVERSE, WEATHER & TRIP:");

            // Row 1 (y=42..64): Speed Cameras | Tire Monitor
            u32 cam_c = g_safety.camera_alerts_enabled ? C2D_Color32(0, 180, 100, 255) : C2D_Color32(60, 65, 80, 255);
            C2D_DrawRectSolid(10, 42, 0.2f, 145, 22.0f, cam_c);
            draw_label(16, 46, 0.5f, 0.29f, C2D_Color32(255, 255, 255, 255),
                       g_safety.camera_alerts_enabled ? "Speed Cameras: ON" : "Speed Cameras: OFF");

            u32 tire_c = g_safety.tire_monitor.enabled ? C2D_Color32(0, 180, 100, 255) : C2D_Color32(60, 65, 80, 255);
            C2D_DrawRectSolid(165, 42, 0.2f, 145, 22.0f, tire_c);
            draw_label(171, 46, 0.5f, 0.29f, C2D_Color32(255, 255, 255, 255),
                       g_safety.tire_monitor.enabled ? "Tire Monitor: ON" : "Tire Monitor: OFF");

            // Row 2 (y=67..89): Black Ice | Calibrate Tire
            u32 ice_c = env_is_black_ice_enabled() ? C2D_Color32(20, 120, 190, 255) : C2D_Color32(60, 65, 80, 255);
            C2D_DrawRectSolid(10, 67, 0.2f, 145, 22.0f, ice_c);
            draw_label(16, 71, 0.5f, 0.29f, C2D_Color32(255, 255, 255, 255),
                       env_is_black_ice_enabled() ? "Black Ice: ON" : "Black Ice: OFF");

            C2D_DrawRectSolid(165, 67, 0.2f, 145, 22.0f, C2D_Color32(40, 50, 70, 255));
            draw_label(171, 71, 0.5f, 0.29f, C2D_Color32(200, 220, 255, 255), "Calibrate Tire Base");

            // Row 3 (y=92..114): Hypermiling Guy | Reset Trip $
            u32 guy_c = g_fuel_coach.coach_enabled ? C2D_Color32(0, 180, 100, 255) : C2D_Color32(60, 65, 80, 255);
            C2D_DrawRectSolid(10, 92, 0.2f, 145, 22.0f, guy_c);
            draw_label(16, 96, 0.5f, 0.29f, C2D_Color32(255, 255, 255, 255),
                       g_fuel_coach.coach_enabled ? "Hypermiling Guy: ON" : "Hypermiling Guy: OFF");

            C2D_DrawRectSolid(165, 92, 0.2f, 145, 22.0f, C2D_Color32(50, 60, 80, 255));
            draw_label(176, 96, 0.5f, 0.29f, C2D_Color32(255, 255, 255, 255), "Reset Trip Fuel $");

            // Row 4 (y=117..139): Pro V3.1 #3 Auto-Reverse HUD (Default ON) | #11 Live Weather Fusion (Default OFF)
            u32 rev_c = reverse_hud_is_enabled() ? C2D_Color32(0, 150, 110, 255) : C2D_Color32(60, 65, 80, 255);
            C2D_DrawRectSolid(10, 117, 0.2f, 145, 22.0f, rev_c);
            draw_label(16, 121, 0.5f, 0.28f, C2D_Color32(255, 255, 255, 255),
                       reverse_hud_is_enabled() ? "Auto-Reverse: ON" : "Auto-Reverse: OFF");

            u32 wx_c = media_bridge_is_live_weather_enabled() ? C2D_Color32(20, 125, 195, 255) : C2D_Color32(60, 65, 80, 255);
            C2D_DrawRectSolid(165, 117, 0.2f, 145, 22.0f, wx_c);
            draw_label(171, 121, 0.5f, 0.28f, C2D_Color32(255, 255, 255, 255),
                       media_bridge_is_live_weather_enabled() ? "Live Weather: ON" : "Live Weather: OFF");

            // Row 5 (y=142..164): Trip Summary | Parked Pin | Startup Trip Prompt (ALL OFF Default)
            u32 tsm_c = trip_summary_is_enabled() ? C2D_Color32(0, 140, 155, 255) : C2D_Color32(60, 65, 80, 255);
            C2D_DrawRectSolid(10, 142, 0.2f, 97, 22.0f, tsm_c);
            draw_label(14, 146, 0.5f, 0.25f, C2D_Color32(255, 255, 255, 255),
                       trip_summary_is_enabled() ? "TripSum:ON" : "TripSum:OFF");

            u32 pk_c = trip_summary_is_parked_pin_enabled() ? C2D_Color32(0, 145, 95, 255) : C2D_Color32(60, 65, 80, 255);
            C2D_DrawRectSolid(111, 142, 0.2f, 97, 22.0f, pk_c);
            draw_label(115, 146, 0.5f, 0.25f, C2D_Color32(255, 255, 255, 255),
                       trip_summary_is_parked_pin_enabled() ? "ParkPin:ON" : "ParkPin:OFF");

            u32 spr_c = trip_summary_is_startup_prompt_enabled() ? C2D_Color32(15, 130, 185, 255) : C2D_Color32(60, 65, 80, 255);
            C2D_DrawRectSolid(212, 142, 0.2f, 98, 22.0f, spr_c);
            draw_label(216, 146, 0.5f, 0.25f, C2D_Color32(255, 255, 255, 255),
                       trip_summary_is_startup_prompt_enabled() ? "TripPrm:ON" : "TripPrm:OFF");

            // Row 6 (y=168..192): Gas Price +/- & Grade/Gear Advisor
            C2D_DrawRectSolid(10, 168, 0.2f, 38, 24.0f, C2D_Color32(50, 60, 80, 255));
            draw_label(24, 172, 0.5f, 0.42f, C2D_Color32(255, 255, 255, 255), "-");

            char price_str[32];
            snprintf(price_str, sizeof(price_str), "$%.2f / gal", g_fuel_coach.gas_price_per_gal);
            draw_label(54, 173, 0.5f, 0.36f, C2D_Color32(0, 230, 120, 255), price_str);

            C2D_DrawRectSolid(165, 168, 0.2f, 38, 24.0f, C2D_Color32(50, 60, 80, 255));
            draw_label(179, 172, 0.5f, 0.42f, C2D_Color32(255, 255, 255, 255), "+");

            u32 grd_c = env_is_grade_advisor_enabled() ? C2D_Color32(0, 145, 105, 255) : C2D_Color32(60, 65, 80, 255);
            C2D_DrawRectSolid(212, 168, 0.2f, 98, 24.0f, grd_c);
            draw_label(218, 174, 0.5f, 0.28f, C2D_Color32(255, 255, 255, 255),
                       env_is_grade_advisor_enabled() ? "Grade: ON" : "Grade: OFF");

            // Row 7 (y=196..220): Wi-Fi Gas $ | Pick Trip | Send Maps Pin (Phone + QR)
            C2D_DrawRectSolid(10, 196, 0.2f, 97, 24.0f, C2D_Color32(30, 105, 165, 255));
            draw_label(14, 202, 0.5f, 0.25f, C2D_Color32(255, 255, 255, 255), "WiFi Gas $");

            C2D_DrawRectSolid(111, 196, 0.2f, 97, 24.0f, C2D_Color32(85, 70, 145, 255));
            draw_label(116, 202, 0.5f, 0.25f, C2D_Color32(255, 255, 255, 255), "Pick Trip");

            C2D_DrawRectSolid(212, 196, 0.2f, 98, 24.0f, C2D_Color32(15, 145, 95, 255));
            draw_label(216, 202, 0.5f, 0.24f, C2D_Color32(255, 255, 255, 255), "Send Maps Pin");
            break;
        }

        // TAB 4: MII CO-PILOT
        case TAB_MII_COPILOT: {
            draw_label(10, 30, 0.5f, 0.42f, C2D_Color32(255, 255, 255, 255), "3D MII CO-PILOT CONFIGURATION:");

            // Placement Mode Selector
            const char* mode_names[] = { "INSIDE 3D CAR", "OUTSIDE DASH BUDDY", "OFF" };
            u32 mode_bg = (g_mii.mode == MII_MODE_OFF) ? C2D_Color32(80, 40, 40, 255) : C2D_Color32(30, 120, 200, 255);
            C2D_DrawRectSolid(10, 48, 0.2f, 195, 26.0f, mode_bg);
            char m_str[48];
            snprintf(m_str, sizeof(m_str), "Placement: %s", mode_names[(int)g_mii.mode % 3]);
            draw_label(18, 54, 0.5f, 0.34f, C2D_Color32(255, 255, 255, 255), m_str);

            // Mii Preview avatar rendering
            mii_copilot_render_bottom_preview(260.0f, 65.0f, 0.85f);

            // 8 Behavior Selectable Toggles Grid
            draw_label(10, 80, 0.5f, 0.34f, pal->text_secondary, "Select Active Behaviors (Tap to toggle):");

            const struct { mii_behavior_flags_t flag; const char* name; } s_behaviors[8] = {
                { MII_BEHAVIOR_GFORCE_LEAN,   "1. G-Force Lean" },
                { MII_BEHAVIOR_NAV_POINTER,   "2. Nav Pointer" },
                { MII_BEHAVIOR_REDLINE_PANIC, "3. Redline Panic" },
                { MII_BEHAVIOR_JUKEBOX_DANCE, "4. Jukebox Dance" },
                { MII_BEHAVIOR_ECO_CHEER,     "5. Eco Cheer" },
                { MII_BEHAVIOR_SLEEPY_NIGHT,  "6. Sleepy Night" },
                { MII_BEHAVIOR_DOOR_BELT_NAG, "7. Door/Belt Nag" },
                { MII_BEHAVIOR_GREETING_WAVE, "8. Startup Wave" }
            };

            for (int i = 0; i < 8; i++) {
                int col_idx = i % 2;
                int row_idx = i / 2;
                float bx = 10.0f + (col_idx * 152.0f);
                float by = 98.0f + (row_idx * 30.0f);

                bool active = mii_copilot_has_behavior(s_behaviors[i].flag);
                u32 b_col = active ? C2D_Color32(0, 140, 90, 255) : C2D_Color32(40, 45, 55, 255);
                C2D_DrawRectSolid(bx, by, 0.2f, 146.0f, 26.0f, b_col);
                draw_label(bx + 8.0f, by + 6.0f, 0.5f, 0.30f, active ? C2D_Color32(255, 255, 255, 255) : pal->text_secondary, s_behaviors[i].name);
            }
            break;
        }

        // TAB 5: SERVICE INTERVALS & PRO V3.1 #6 LIVE OBD-II DTC SCANNER (VW 07K/09G)
        case TAB_SERVICE: {
            draw_label(10, 28, 0.5f, 0.35f, C2D_Color32(255, 255, 255, 255), "SERVICE INTERVALS & VW 07K/09G DTC SCANNER:");

            const maintenance_state_t* maint = maintenance_get_state();
            for (int i = 0; i < 5; i++) {
                float row_y = 42.0f + (i * 23.0f);
                const service_item_t* it = &maint->items[i];

                C2D_DrawRectSolid(10, row_y, 0.2f, 212, 20.0f, C2D_Color32(30, 36, 50, 255));
                draw_label(14, row_y + 3.0f, 0.5f, 0.28f, pal->text_primary, it->name);

                char r_s[28];
                snprintf(r_s, sizeof(r_s), "%ld mi", (long)it->miles_remaining);
                draw_label(148, row_y + 3.0f, 0.5f, 0.28f, it->overdue ? pal->redline_color : C2D_Color32(0, 220, 100, 255), r_s);

                C2D_DrawRectSolid(226, row_y, 0.2f, 84, 20.0f, C2D_Color32(50, 100, 160, 255));
                draw_label(244, row_y + 3.0f, 0.5f, 0.28f, C2D_Color32(255, 255, 255, 255), "RESET");
            }

            // #6 Live OBD-II DTC Scanner Bar (y=160..182)
            C2D_DrawRectSolid(10, 160, 0.2f, 98, 22.0f, C2D_Color32(20, 125, 195, 255));
            draw_label(20, 164, 0.5f, 0.28f, C2D_Color32(255, 255, 255, 255), "SCAN DTCs");

            C2D_DrawRectSolid(112, 160, 0.2f, 94, 22.0f, C2D_Color32(45, 55, 78, 255));
            draw_label(122, 164, 0.5f, 0.28f, C2D_Color32(255, 255, 255, 255), "NEXT DTC >");

            u32 clr_c = g_dtc_scanner.clear_armed ? C2D_Color32(215, 120, 15, 255) : C2D_Color32(150, 40, 40, 255);
            C2D_DrawRectSolid(210, 160, 0.2f, 100, 22.0f, clr_c);
            draw_label(215, 164, 0.5f, 0.26f, C2D_Color32(255, 255, 255, 255),
                       g_dtc_scanner.clear_armed ? "PRESS X+Y" : "CLEAR DTCs");

            // DTC Status & Plain-English VW 07K/09G Description Box (y=185..222)
            C2D_DrawRectSolid(10, 185, 0.2f, 300, 36.0f, C2D_Color32(22, 28, 42, 255));
            draw_label(14, 188, 0.5f, 0.26f, C2D_Color32(255, 225, 90, 255), g_dtc_scanner.status_str);
            if (g_dtc_scanner.code_count > 0 && g_dtc_scanner.selected_idx < g_dtc_scanner.code_count) {
                dtc_entry_t* de = &g_dtc_scanner.codes[g_dtc_scanner.selected_idx];
                char dtc_line[80];
                snprintf(dtc_line, sizeof(dtc_line), "[%d/%d] %s: %s",
                         g_dtc_scanner.selected_idx + 1, g_dtc_scanner.code_count, de->code, de->desc);
                draw_label(14, 203, 0.5f, 0.24f, de->critical ? C2D_Color32(255, 95, 95, 255) : C2D_Color32(180, 235, 255, 255), dtc_line);
            } else {
                draw_label(14, 203, 0.5f, 0.24f, pal->text_secondary, "Mode 03/04 on-the-go scanner with 42+ VW 07K/09G codes.");
            }
            break;
        }

        // TAB 6: SCALE
        case TAB_SCALE: {
            draw_label(10, 30, 0.5f, 0.42f, C2D_Color32(255, 255, 255, 255), "GRAPHIC SIZING & SCALING:");

            const char* scale_names[5] = { "Dials", "Tiles", "Fonts", "3D Model", "Shift Bar" };
            float scale_vals[5] = { cfg->gauge_scale, cfg->tile_scale, cfg->text_scale, cfg->model_3d_scale, cfg->shift_bar_scale };

            for (int i = 0; i < 5; i++) {
                float sy = 50.0f + (i * 32.0f);
                draw_label(12, sy + 6.0f, 0.5f, 0.36f, pal->text_primary, scale_names[i]);

                // [-]
                C2D_DrawRectSolid(120, sy, 0.2f, 40, 26.0f, C2D_Color32(45, 55, 75, 255));
                draw_label(135, sy + 5.0f, 0.5f, 0.42f, C2D_Color32(255, 255, 255, 255), "-");

                char v_str[16];
                snprintf(v_str, sizeof(v_str), "%.2fx", scale_vals[i]);
                draw_label(175, sy + 6.0f, 0.5f, 0.38f, C2D_Color32(0, 220, 255, 255), v_str);

                // [+]
                C2D_DrawRectSolid(240, sy, 0.2f, 40, 26.0f, C2D_Color32(45, 55, 75, 255));
                draw_label(255, sy + 5.0f, 0.5f, 0.42f, C2D_Color32(255, 255, 255, 255), "+");
            }

            // D.4 Modular Split-Pane Options Selector (Y=210, H=24)
            C2D_DrawRectSolid(10, 210, 0.2f, 145, 24.0f, C2D_Color32(30, 95, 155, 255));
            char sp_l[36];
            snprintf(sp_l, sizeof(sp_l), "L-Pane: %s", layout_get_split_pane_name(cfg->split_left_pane));
            draw_label(15, 216, 0.5f, 0.27f, C2D_Color32(255, 255, 255, 255), sp_l);

            C2D_DrawRectSolid(165, 210, 0.2f, 145, 24.0f, C2D_Color32(30, 95, 155, 255));
            char sp_r[36];
            snprintf(sp_r, sizeof(sp_r), "R-Pane: %s", layout_get_split_pane_name(cfg->split_right_pane));
            draw_label(170, 216, 0.5f, 0.27f, C2D_Color32(255, 255, 255, 255), sp_r);
            break;
        }

        // TAB 7: STYLES, #5 3-SLOT RENAMEABLE DRIVE PROFILES & #4 STEALTH NIGHT
        case TAB_STYLES: {
            draw_label(10, 26, 0.5f, 0.32f, C2D_Color32(255, 255, 255, 255), "THEMES, DRIVE PROFILES & STEALTH NIGHT:");

            for (int i = 0; i < THEME_COUNT; i++) {
                int col_idx = i % 2;
                int row_idx = i / 2;
                float tx = 10.0f + (col_idx * 155.0f);
                float ty = 37.0f + (row_idx * 19.0f);

                bool sel = (i == (int)theme_get_current());
                u32 t_col = sel ? C2D_Color32(0, 140, 220, 255) : C2D_Color32(35, 42, 56, 255);
                C2D_DrawRectSolid(tx, ty, 0.2f, 145.0f, 17.0f, t_col);
                draw_label(tx + 5.0f, ty + 2.0f, 0.5f, 0.24f, C2D_Color32(255, 255, 255, 255), theme_get_name((dashboard_theme_id_t)i));
            }

            // #5 3-Slot Quick Drive Profiles (y=135..154)
            for (int i = 0; i < DRIVE_PROFILE_COUNT; i++) {
                float px = 10.0f + (i * 101.0f);
                bool active = (g_drive_profiles.active_slot == i);
                u32 pc = active ? C2D_Color32(0, 145, 110, 255) : C2D_Color32(40, 50, 68, 255);
                C2D_DrawRectSolid(px, 135, 0.2f, 98.0f, 19.0f, pc);
                char p_lbl[28];
                snprintf(p_lbl, sizeof(p_lbl), "P%d:%.10s", i + 1, drive_profiles_get_slot_name(i));
                draw_label(px + 4.0f, 138, 0.5f, 0.24f, C2D_Color32(255, 255, 255, 255), p_lbl);
            }

            // #5 Save/Rename Profile + #4 Stealth Night Blackout (y=157..176)
            C2D_DrawRectSolid(10, 157, 0.2f, 98, 19.0f, C2D_Color32(30, 95, 160, 255));
            draw_label(15, 160, 0.5f, 0.24f, C2D_Color32(255, 255, 255, 255), "Save Active");

            C2D_DrawRectSolid(111, 157, 0.2f, 98, 19.0f, C2D_Color32(95, 65, 155, 255));
            draw_label(116, 160, 0.5f, 0.24f, C2D_Color32(255, 255, 255, 255), "Rename Prof");

            u32 stl_c = day_night_is_stealth_enabled() ? C2D_Color32(165, 25, 35, 255) : C2D_Color32(45, 50, 62, 255);
            C2D_DrawRectSolid(212, 157, 0.2f, 98, 19.0f, stl_c);
            draw_label(217, 160, 0.5f, 0.24f, C2D_Color32(255, 255, 255, 255),
                       day_night_is_stealth_enabled() ? "Stealth: ON" : "Stealth: OFF");

            // Row A (y=179..198): Auto D/N | Day | Ngt | #4 Stealth Auto-Prompt (Time/Sunset/Headlights)
            u32 adn_c = day_night_is_enabled() ? C2D_Color32(205, 135, 10, 255) : C2D_Color32(45, 50, 62, 255);
            C2D_DrawRectSolid(10, 179, 0.2f, 73, 19.0f, adn_c);
            draw_label(13, 182, 0.5f, 0.23f, C2D_Color32(255, 255, 255, 255),
                       day_night_is_enabled() ? "D/N: ON" : "D/N: OFF");

            C2D_DrawRectSolid(86, 179, 0.2f, 72, 19.0f, C2D_Color32(35, 95, 165, 255));
            char day_s[20];
            snprintf(day_s, sizeof(day_s), "D:%.7s", theme_get_name(day_night_get_day_theme()));
            draw_label(89, 182, 0.5f, 0.22f, C2D_Color32(255, 255, 255, 255), day_s);

            C2D_DrawRectSolid(161, 179, 0.2f, 72, 19.0f, C2D_Color32(130, 35, 55, 255));
            char ngt_s[20];
            snprintf(ngt_s, sizeof(ngt_s), "N:%.7s", theme_get_name(day_night_get_night_theme()));
            draw_label(164, 182, 0.5f, 0.22f, C2D_Color32(255, 255, 255, 255), ngt_s);

            u32 spm_c = day_night_is_stealth_auto_prompt_enabled() ? C2D_Color32(180, 70, 25, 255) : C2D_Color32(45, 50, 62, 255);
            C2D_DrawRectSolid(236, 179, 0.2f, 74, 19.0f, spm_c);
            draw_label(239, 182, 0.5f, 0.22f, C2D_Color32(255, 255, 255, 255),
                       day_night_is_stealth_auto_prompt_enabled() ? "S-Pop:ON" : "S-Pop:OFF");

            // Row B (y=201..221): Gravel GUI | 3D Depth | FL Alerts
            u32 gg_c = cfg->gravel_gui_enabled ? C2D_Color32(195, 100, 15, 255) : C2D_Color32(45, 50, 62, 255);
            C2D_DrawRectSolid(10, 201, 0.2f, 96, 20.0f, gg_c);
            draw_label(14, 205, 0.5f, 0.25f, C2D_Color32(255, 255, 255, 255),
                       cfg->gravel_gui_enabled ? "Gravel: ON" : "Gravel: OFF");

            u32 dp_c = cfg->stereo_3d_depth_enabled ? C2D_Color32(0, 140, 105, 255) : C2D_Color32(45, 50, 62, 255);
            C2D_DrawRectSolid(112, 201, 0.2f, 96, 20.0f, dp_c);
            draw_label(116, 205, 0.5f, 0.25f, C2D_Color32(255, 255, 255, 255),
                       cfg->stereo_3d_depth_enabled ? "3D Depth: ON" : "3D Depth: OFF");

            u32 fl_c = cfg->driver_alerts_front_left_only ? C2D_Color32(0, 125, 175, 255) : C2D_Color32(45, 50, 62, 255);
            C2D_DrawRectSolid(214, 201, 0.2f, 96, 20.0f, fl_c);
            draw_label(218, 205, 0.5f, 0.25f, C2D_Color32(255, 255, 255, 255),
                       cfg->driver_alerts_front_left_only ? "FL Alerts: ON" : "FL Alerts: OFF");
            break;
        }

        // TAB 8: PER-PAGE PHYSICAL CONTROLS EDITOR (D.3)
        case TAB_CONTROLS: {
            int p = g_controls.editor_selected_page;
            ctrl_button_id_t btn = (ctrl_button_id_t)g_controls.editor_selected_btn;
            ctrl_action_id_t act = controls_get_binding(p, btn);

            // Row 1 (Y=30, H=22): Target Page Selector
            C2D_DrawRectSolid(10, 30, 0.2f, 36, 22.0f, C2D_Color32(45, 55, 75, 255));
            draw_label(22, 34, 0.5f, 0.34f, C2D_Color32(255, 255, 255, 255), "<");
            C2D_DrawRectSolid(50, 30, 0.2f, 220, 22.0f, C2D_Color32(30, 40, 58, 255));
            char pg_s[48];
            snprintf(pg_s, sizeof(pg_s), "Page: %s (%d/%d)", controls_get_page_name(p), p + 1, CTRL_MAX_PAGES);
            draw_label(58, 35, 0.5f, 0.30f, C2D_Color32(0, 220, 255, 255), pg_s);
            C2D_DrawRectSolid(274, 30, 0.2f, 36, 22.0f, C2D_Color32(45, 55, 75, 255));
            draw_label(286, 34, 0.5f, 0.34f, C2D_Color32(255, 255, 255, 255), ">");

            // Row 2 (Y=56, H=22): Physical Button Selector + Key Capture
            C2D_DrawRectSolid(10, 56, 0.2f, 36, 22.0f, C2D_Color32(45, 55, 75, 255));
            draw_label(22, 60, 0.5f, 0.34f, C2D_Color32(255, 255, 255, 255), "<");
            C2D_DrawRectSolid(50, 56, 0.2f, 146, 22.0f, C2D_Color32(30, 40, 58, 255));
            char btn_s[48];
            snprintf(btn_s, sizeof(btn_s), "Btn: %s", controls_get_button_name(btn));
            draw_label(56, 61, 0.5f, 0.29f, C2D_Color32(255, 255, 255, 255), btn_s);
            C2D_DrawRectSolid(200, 56, 0.2f, 36, 22.0f, C2D_Color32(45, 55, 75, 255));
            draw_label(212, 60, 0.5f, 0.34f, C2D_Color32(255, 255, 255, 255), ">");

            u32 cap_col = g_controls.capture_button_mode ? C2D_Color32(215, 130, 10, 255) : C2D_Color32(55, 95, 150, 255);
            C2D_DrawRectSolid(242, 56, 0.2f, 68, 22.0f, cap_col);
            draw_label(248, 61, 0.5f, 0.26f, C2D_Color32(255, 255, 255, 255),
                       g_controls.capture_button_mode ? "PRESS KEY" : "CAPTURE");

            // Row 3 (Y=82, H=26): Assigned Cross-Subsystem Action Selector
            C2D_DrawRectSolid(10, 82, 0.2f, 36, 26.0f, C2D_Color32(45, 55, 75, 255));
            draw_label(22, 88, 0.5f, 0.36f, C2D_Color32(255, 255, 255, 255), "<");
            C2D_DrawRectSolid(50, 82, 0.2f, 220, 26.0f, C2D_Color32(22, 72, 110, 255));
            draw_label(56, 89, 0.5f, 0.29f, C2D_Color32(255, 235, 110, 255), controls_get_action_name(act));
            C2D_DrawRectSolid(274, 82, 0.2f, 36, 26.0f, C2D_Color32(45, 55, 75, 255));
            draw_label(286, 88, 0.5f, 0.36f, C2D_Color32(255, 255, 255, 255), ">");

            // Row 4 (Y=112, H=20): Quick Cross-Subsystem Assign Presets
            C2D_DrawRectSolid(10, 112, 0.2f, 72, 20.0f, C2D_Color32(0, 120, 85, 255));
            draw_label(14, 116, 0.5f, 0.25f, C2D_Color32(255, 255, 255, 255), "Play/Pause");
            C2D_DrawRectSolid(86, 112, 0.2f, 72, 20.0f, C2D_Color32(30, 100, 165, 255));
            draw_label(92, 116, 0.5f, 0.25f, C2D_Color32(255, 255, 255, 255), "Nav Mute");
            C2D_DrawRectSolid(162, 112, 0.2f, 72, 20.0f, C2D_Color32(150, 85, 25, 255));
            draw_label(168, 116, 0.5f, 0.25f, C2D_Color32(255, 255, 255, 255), "Gravel UI");
            C2D_DrawRectSolid(238, 112, 0.2f, 72, 20.0f, C2D_Color32(80, 45, 45, 255));
            draw_label(250, 116, 0.5f, 0.25f, C2D_Color32(255, 255, 255, 255), "Unbind");

            // Row 5 (Y=136, H=40): Active Bindings Summary for Selected Page
            C2D_DrawRectSolid(10, 136, 0.2f, 300, 40.0f, C2D_Color32(25, 32, 46, 255));
            char sum1[64], sum2[64], sum4[64];
            snprintf(sum1, sizeof(sum1), "A: %s", controls_get_action_name(controls_get_binding(p, CTRL_BTN_A)));
            snprintf(sum2, sizeof(sum2), "B: %s | X: %s",
                     controls_get_action_name(controls_get_binding(p, CTRL_BTN_B)),
                     controls_get_action_name(controls_get_binding(p, CTRL_BTN_X)));
            snprintf(sum4, sizeof(sum4), "L/R: %s | %s",
                     controls_get_action_name(controls_get_binding(p, CTRL_BTN_L)),
                     controls_get_action_name(controls_get_binding(p, CTRL_BTN_R)));
            draw_label(14, 138, 0.5f, 0.23f, pal->text_primary, sum1);
            draw_label(14, 150, 0.5f, 0.23f, pal->text_secondary, sum2);
            draw_label(14, 162, 0.5f, 0.23f, C2D_Color32(0, 220, 180, 255), sum4);

            // Row 5b (Y=179, H=21): Pro V3.1 #12 Eyes-Free FL Tactile Clicks + Touch Lock (BOTH OFF Default)
            u32 clk_c = synth_is_tactile_clicks_enabled() ? C2D_Color32(0, 145, 115, 255) : C2D_Color32(45, 50, 62, 255);
            C2D_DrawRectSolid(10, 179, 0.2f, 145, 21.0f, clk_c);
            draw_label(16, 183, 0.5f, 0.25f, C2D_Color32(255, 255, 255, 255),
                       synth_is_tactile_clicks_enabled() ? "FL Clicks: ON" : "FL Clicks: OFF");

            u32 tlk_c = controls_is_touch_locked() ? C2D_Color32(190, 95, 15, 255) : C2D_Color32(45, 50, 62, 255);
            C2D_DrawRectSolid(165, 179, 0.2f, 145, 21.0f, tlk_c);
            draw_label(171, 183, 0.5f, 0.25f, C2D_Color32(255, 255, 255, 255),
                       controls_is_touch_locked() ? "Touch Lock: ON" : "Touch Lock: OFF");

            // Row 6 (Y=204, H=20): Reset Page | Save Controls
            C2D_DrawRectSolid(10, 204, 0.2f, 145, 20.0f, C2D_Color32(150, 50, 45, 255));
            draw_label(36, 207, 0.5f, 0.28f, C2D_Color32(255, 255, 255, 255), "RESET PAGE");

            C2D_DrawRectSolid(165, 204, 0.2f, 145, 20.0f, C2D_Color32(30, 145, 90, 255));
            draw_label(182, 207, 0.5f, 0.28f, C2D_Color32(255, 255, 255, 255), "SAVE CONTROLS");
            break;
        }

        // TAB 8: QR SHARE (ALL 35+ FEATURES ENCODED)
        case TAB_SHARE_QR: {
            draw_label(10, 30, 0.5f, 0.40f, C2D_Color32(255, 255, 255, 255), "QR IMPORT / EXPORT (ALL 35+ FEATURES):");

            // Button 1: Generate QR Code (Y = 52, H = 28)
            C2D_DrawRectSolid(10, 52, 0.2f, 300, 28.0f, C2D_Color32(30, 130, 220, 255));
            draw_label(55, 59, 0.5f, 0.35f, C2D_Color32(255, 255, 255, 255), "GENERATE CONFIG QR CODE");

            // Button 2: Import from SD (Y = 86, H = 28)
            C2D_DrawRectSolid(10, 86, 0.2f, 300, 28.0f, C2D_Color32(40, 150, 90, 255));
            draw_label(45, 93, 0.5f, 0.35f, C2D_Color32(255, 255, 255, 255), "IMPORT FROM SD: import_qr.txt");

            // Button 3: Camera QR Scanner (Y = 120, H = 28)
            C2D_DrawRectSolid(10, 120, 0.2f, 300, 28.0f, C2D_Color32(140, 60, 180, 255));
            draw_label(55, 127, 0.5f, 0.35f, C2D_Color32(255, 255, 255, 255), "START CAMERA QR SCANNER");

            // Status message
            draw_label(10, 152, 0.5f, 0.28f, pal->needle_color, qr_manager_get_last_status());

            // Row: Wi-Fi Config Sync Server (Strict Default OFF) + Persistence Option (Default OFF) (Y=170, H=26)
            u32 srv_c = config_sync_is_enabled() ? C2D_Color32(0, 145, 95, 255) : C2D_Color32(45, 50, 65, 255);
            C2D_DrawRectSolid(10, 170, 0.2f, 145, 26.0f, srv_c);
            draw_label(18, 177, 0.5f, 0.28f, C2D_Color32(255, 255, 255, 255),
                       config_sync_is_enabled() ? "Sync Srv: ON" : "Sync Srv: OFF");

            u32 prs_c = config_sync_is_persist_enabled() ? C2D_Color32(190, 115, 20, 255) : C2D_Color32(45, 50, 65, 255);
            C2D_DrawRectSolid(165, 170, 0.2f, 145, 26.0f, prs_c);
            draw_label(173, 177, 0.5f, 0.28f, C2D_Color32(255, 255, 255, 255),
                       config_sync_is_persist_enabled() ? "Srv Persist: ON" : "Srv Persist: OFF");

            draw_label(10, 200, 0.5f, 0.25f, C2D_Color32(0, 220, 255, 255), g_config_sync.status_str);
            draw_label(10, 214, 0.5f, 0.24f, pal->text_secondary, "Encodes styles, scales, features, themes & sync options.");
            break;
        }

        // TAB 10: PERSISTENT POWER SAVER & HARDWARE PROFILE MENU (Pro V2.5)
        case TAB_POWER: {
            char p_hdr[64];
            snprintf(p_hdr, sizeof(p_hdr), "3DS BATT: %d%% %s | %s",
                     g_power.battery_pct_est, g_power.ac_charging ? "(CHG)" : "(DISCH)",
                     g_power.parked_deep_sleep_active ? "PARKED 5FPS" :
                     (g_power.power_saver_active ? "SAVING MODE" : "FULL MODE"));
            draw_label(10, 29, 0.5f, 0.29f, C2D_Color32(255, 225, 100, 255), p_hdr);

            // Master Single-Button Toggle (Y=42, H=22) - Snapshot / Revert All
            u32 master_col = g_power.power_saver_active ? C2D_Color32(20, 150, 75, 255) : C2D_Color32(35, 95, 165, 255);
            C2D_DrawRectSolid(10, 42, 0.2f, 300, 22.0f, master_col);
            draw_label(18, 46, 0.5f, 0.30f, C2D_Color32(255, 255, 255, 255),
                       g_power.power_saver_active ? "POWER SAVER: ON  [TAP: REVERT ALL]" : "POWER SAVER: OFF [TAP: ACTIVATE]");

            // Frame Rate / Update Rate Limiter Row (Y=67, H=21): 5, 10, 25, 50, Unlimited
            u32 fps_col = (power_get_fps_limit() != PWR_FPS_UNLIMITED) ? C2D_Color32(180, 105, 15, 255) : C2D_Color32(45, 65, 95, 255);
            C2D_DrawRectSolid(10, 67, 0.2f, 300, 21.0f, fps_col);
            char fps_buf[64];
            snprintf(fps_buf, sizeof(fps_buf), "FPS/UPS Limit: %s [5/10/25/50/UNLIM]", power_get_fps_limit_name());
            draw_label(16, 71, 0.5f, 0.26f, C2D_Color32(255, 255, 255, 255), fps_buf);

            // 8 Customizable Policy Toggles (2 cols x 4 rows, Y=91..167)
            const char* pol_short[PWR_POLICY_COUNT] = {
                "BG Diags OFF",
                "3D & Mii OFF",
                "Eng Synth OFF",
                "3DS IMU OFF",
                "Dim Btm LCD",
                "Parked 5FPS",
                "Btm 30Hz Idle",
                "1/4 Batt Prompt"
            };
            for (int i = 0; i < PWR_POLICY_COUNT; i++) {
                int col = i % 2;
                int row = i / 2;
                float bx = 10.0f + (col * 154.0f);
                float by = 91.0f + (row * 19.0f);
                bool on = power_get_policy_flag(i);
                u32 bcol = on ? C2D_Color32(0, 125, 115, 255) : C2D_Color32(45, 50, 62, 255);
                C2D_DrawRectSolid(bx, by, 0.2f, 146.0f, 17.0f, bcol);
                char btxt[32];
                snprintf(btxt, sizeof(btxt), "%s: %s", pol_short[i], on ? "ON" : "OFF");
                draw_label(bx + 6.0f, by + 2.0f, 0.5f, 0.23f, C2D_Color32(255, 255, 255, 255), btxt);
            }

            // Pro V3.1 #1 RGB Hinge Notification LED Strip (Y=170..190): Master | Alerts | Nav/St | Shift (OFF Default)
            u32 led_m = led_alerts_is_master_enabled() ? C2D_Color32(15, 145, 175, 255) : C2D_Color32(45, 50, 62, 255);
            C2D_DrawRectSolid(10, 170, 0.2f, 73, 20.0f, led_m);
            draw_label(13, 174, 0.5f, 0.23f, C2D_Color32(255, 255, 255, 255),
                       led_alerts_is_master_enabled() ? "LED: ON" : "LED: OFF");

            u32 led_a = g_led_alerts.alerts_enabled ? C2D_Color32(175, 50, 50, 255) : C2D_Color32(45, 50, 62, 255);
            C2D_DrawRectSolid(86, 170, 0.2f, 72, 20.0f, led_a);
            draw_label(89, 174, 0.5f, 0.22f, C2D_Color32(255, 255, 255, 255),
                       g_led_alerts.alerts_enabled ? "Alrt:ON" : "Alrt:OFF");

            u32 led_n = g_led_alerts.nav_cues_enabled ? C2D_Color32(0, 130, 120, 255) : C2D_Color32(45, 50, 62, 255);
            C2D_DrawRectSolid(161, 170, 0.2f, 72, 20.0f, led_n);
            draw_label(164, 174, 0.5f, 0.22f, C2D_Color32(255, 255, 255, 255),
                       g_led_alerts.nav_cues_enabled ? "Nav:ON" : "Nav:OFF");

            u32 led_s = led_alerts_is_shift_light_enabled() ? C2D_Color32(200, 120, 15, 255) : C2D_Color32(45, 50, 62, 255);
            C2D_DrawRectSolid(236, 170, 0.2f, 74, 20.0f, led_s);
            draw_label(239, 174, 0.5f, 0.22f, C2D_Color32(255, 255, 255, 255),
                       led_alerts_is_shift_light_enabled() ? "Shft:ON" : "Shft:OFF");

            // Bottom Row (Y=194, H=24): Hardware Model Switch (Left) + Ring-Buffered Trip Logger (Right)
            u32 hw_c = (g_power.hw_model == HW_MODEL_OLD_3DS) ? C2D_Color32(195, 120, 15, 255) : C2D_Color32(30, 115, 185, 255);
            C2D_DrawRectSolid(10, 194, 0.2f, 146, 24.0f, hw_c);
            draw_label(15, 200, 0.5f, 0.25f, C2D_Color32(255, 255, 255, 255),
                       (g_power.hw_model == HW_MODEL_OLD_3DS) ? "HW: OLD 3DS (60FPS)" : "HW: NEW 3DS (FULL)");

            u32 log_c = trip_logger_is_enabled() ? C2D_Color32(0, 140, 85, 255) : C2D_Color32(45, 50, 65, 255);
            C2D_DrawRectSolid(164, 194, 0.2f, 146, 24.0f, log_c);
            draw_label(170, 200, 0.5f, 0.25f, C2D_Color32(255, 255, 255, 255), g_trip_logger.status_str);
            break;
        }

        default:
            break;
    }

    // v3.2_Bluetooth Minimized Call Strip (when user taps HIDE HUD during an active call)
    if (bt_bridge_is_in_call() && s_call_hud_minimized) {
        C2D_DrawRectSolid(6, 216, 0.85f, 138, 21, C2D_Color32(14, 125, 100, 242));
        uint16_t m_sec = g_bt_bridge.call_duration_sec;
        char min_c[32];
        snprintf(min_c, sizeof(min_c), "CALL %u:%02u [SHOW]", (unsigned)(m_sec / 60), (unsigned)(m_sec % 60));
        draw_label(12, 220, 0.87f, 0.25f, C2D_Color32(255, 255, 255, 255), min_c);

        C2D_DrawRectSolid(148, 216, 0.85f, 106, 21, C2D_Color32(34, 62, 86, 242));
        char mic_m[24];
        snprintf(mic_m, sizeof(mic_m), "MIC:%s[Y]", bt_bridge_get_mic_short_label(bt_bridge_get_mic_mode()));
        draw_label(154, 220, 0.87f, 0.24f, C2D_Color32(165, 245, 255, 255), mic_m);

        C2D_DrawRectSolid(258, 216, 0.85f, 56, 21, C2D_Color32(175, 36, 40, 242));
        draw_label(270, 220, 0.87f, 0.25f, C2D_Color32(255, 255, 255, 255), "END");
    }

    // Pro V3.1 #12 Touch Lock Banner (Bottom edge — Hold SELECT 1s to unlock)
    if (controls_is_touch_locked()) {
        C2D_DrawRectSolid(8, 224, 0.87f, 304, 15.0f, C2D_Color32(165, 85, 10, 242));
        draw_label(28, 226, 0.89f, 0.25f, C2D_Color32(255, 255, 255, 255),
                   "TOUCH LOCKED (KEYS ACTIVE) - HOLD SELECT 1s TO UNLOCK");
    }

    // Hardware hotkey feedback toast bar (1.8 seconds)
    if (g_controls.last_action_toast[0] != '\0' && (osGetTime() - g_controls.toast_timestamp_ms) < 1800) {
        C2D_DrawRectSolid(8, 224, 0.88f, 304, 15.0f, C2D_Color32(15, 30, 50, 240));
        draw_label(14, 226, 0.90f, 0.25f, C2D_Color32(255, 220, 80, 255), g_controls.last_action_toast);
    }
}

// -------------------------------------------------------------
// D.2 Gravel GUI Touch Handler (Oversized Quadrants >= 70x70px)
// -------------------------------------------------------------
static void handle_gravel_gui_touch(touchPosition touch) {
    layout_config_t* cfg = layout_get_current();

    // Oversized Top Navigation Bar (Y < 42)
    if (touch.py < 42) {
        if (touch.px < 88) {
            ui_cycle_tab(-1);
        } else if (touch.px < 234) {
            layout_toggle_gravel_gui();
            layout_save_to_sd();
        } else {
            ui_cycle_tab(+1);
        }
        return;
    }

    // Determine tapped quadrant (0:TL, 1:TR, 2:BL, 3:BR)
    int col = (touch.px < 160) ? 0 : 1;
    int row = (touch.py < 141) ? 0 : 1;
    int quad = row * 2 + col;

    switch (s_active_tab) {
        case TAB_GAUGES:
            if (quad == 0) { layout_cycle_style(); layout_save_to_sd(); }
            else if (quad == 1) { cfg->units = (cfg->units == UNITS_IMPERIAL) ? UNITS_METRIC : UNITS_IMPERIAL; layout_save_to_sd(); }
            else if (quad == 2) { layout_cycle_split_left(); layout_save_to_sd(); }
            else { layout_cycle_split_right(); layout_save_to_sd(); }
            break;

        case TAB_NAVIGATION:
            if (quad == 0) {
                if (g_nav.is_navigating) nav_cancel_route();
                else nav_start_route_to(30.2672f, -97.7431f, "Home");
            } else if (quad == 1) {
                audio_toggle_play_pause();
            } else if (quad == 2) {
                nav_cycle_verbosity();
                layout_save_to_sd();
            } else {
                nav_toggle_turn_speed_advisory();
                layout_save_to_sd();
            }
            break;

        case TAB_JUKEBOX_SYNTH:
            if (quad == 0) audio_toggle_play_pause();
            else if (quad == 1) audio_next_track();
            else if (quad == 2) audio_prev_track();
            else { audio_toggle_ducking_enabled(); layout_save_to_sd(); }
            break;

        case TAB_SAFETY_COACH:
            if (quad == 0) { env_toggle_black_ice(); layout_save_to_sd(); }
            else if (quad == 1) { env_toggle_grade_advisor(); layout_save_to_sd(); }
            else if (quad == 2) { safety_camera_toggle(); layout_save_to_sd(); }
            else { controls_execute_action(ACTION_ALERT_DISMISS); }
            break;

        case TAB_CONTROLS:
            if (quad == 0) g_controls.editor_selected_page = (g_controls.editor_selected_page + 1) % CTRL_MAX_PAGES;
            else if (quad == 1) g_controls.editor_selected_btn = (g_controls.editor_selected_btn + 1) % CTRL_BTN_COUNT;
            else if (quad == 2) {
                controls_cycle_binding(g_controls.editor_selected_page,
                                       (ctrl_button_id_t)g_controls.editor_selected_btn, +1);
            } else {
                controls_save_to_sd();
            }
            break;

        default:
            if (quad == 0) { theme_cycle_next(); layout_save_to_sd(); }
            else if (quad == 1) audio_toggle_play_pause();
            else if (quad == 2) { layout_cycle_style(); layout_save_to_sd(); }
            else controls_execute_action(ACTION_ALERT_DISMISS);
            break;
    }
}

// -------------------------------------------------------------
// Touch & Key Input Handling (Pro V2.4)
// -------------------------------------------------------------
void ui_handle_touch(touchPosition touch, u32 kDown) {
    if (!(kDown & KEY_TOUCH)) return;

    // Tap anywhere to close active QR code display or scanner
    if (qr_manager_get_state() != QR_VIEW_NONE) {
        qr_manager_close();
        return;
    }

    // v3.2_Bluetooth Handle Incoming Call Modal
    if (bt_bridge_is_ringing()) {
        if (touch.py >= 94 && touch.py <= 122) {
            bt_bridge_cycle_mic_mode();
            layout_request_save_debounced();
        } else if (touch.py >= 132 && touch.py <= 206) {
            if (touch.px < 160) bt_bridge_answer_call();
            else bt_bridge_decline_or_hangup();
        }
        return;
    }

    // v3.2_Bluetooth Handle Active Call Overlay (Live Mic A/B/C Switching, Mute, Hangup, Vol, Hide)
    if (bt_bridge_is_in_call() && !s_call_hud_minimized) {
        if (touch.py <= 38 && touch.px >= 238) {
            s_call_hud_minimized = true;
        } else if (touch.py >= 72 && touch.py <= 106) {
            if (touch.px < 110) bt_bridge_set_mic_mode(BT_MIC_3DS);
            else if (touch.px < 212) bt_bridge_set_mic_mode(BT_MIC_ESP32_I2S);
            else bt_bridge_set_mic_mode(BT_MIC_PHONE_CTRL);
            layout_request_save_debounced();
        } else if (touch.py >= 124 && touch.py <= 178) {
            if (touch.px < 160) bt_bridge_toggle_mute();
            else bt_bridge_decline_or_hangup();
        } else if (touch.py >= 182 && touch.py <= 224) {
            if (touch.px < 112) bt_bridge_adjust_volume(-0.10f);
            else if (touch.px >= 208) bt_bridge_adjust_volume(+0.10f);
        }
        return;
    }

    // v3.2_Bluetooth Handle Minimized Active Call Strip (if Touch Unlocked)
    if (bt_bridge_is_in_call() && s_call_hud_minimized && !controls_is_touch_locked() && touch.py >= 214) {
        if (touch.px < 146) {
            s_call_hud_minimized = false;
        } else if (touch.px < 256) {
            bt_bridge_cycle_mic_mode();
            layout_request_save_debounced();
        } else {
            bt_bridge_decline_or_hangup();
        }
        return;
    }

    // Handle 1/4 Battery Auto-Prompt Modal before normal tabs
    if (g_power.low_battery_prompt_active) {
        if (touch.py >= 140 && touch.py <= 198) {
            if (touch.px < 160) {
                power_prompt_accept();
            } else {
                power_prompt_dismiss();
            }
        }
        return;
    }

    // Pro V3.1 #4 Handle Stealth Night Auto-Prompt Modal before normal tabs
    if (g_day_night.stealth_prompt_active) {
        if (touch.py >= 140 && touch.py <= 198) {
            if (touch.px < 160) {
                day_night_stealth_prompt_accept();
                layout_request_save_debounced();
            } else {
                day_night_stealth_prompt_dismiss();
            }
        }
        return;
    }

    // V3.15 Handle Opt-In Startup Trip Selector Modal
    if (trip_summary_is_startup_prompt_active()) {
        if (touch.py >= 72 && touch.py <= 126) {
            trip_summary_select_trip((touch.px < 160) ? TRIP_CAT_COMMUTE : TRIP_CAT_ERRANDS);
            fuel_coach_reset_trip();
        } else if (touch.py >= 134 && touch.py <= 188) {
            trip_summary_select_trip((touch.px < 160) ? TRIP_CAT_ROADTRIP : TRIP_CAT_SPIRITED);
            fuel_coach_reset_trip();
        } else if (touch.py >= 194 && touch.py <= 220) {
            trip_summary_dismiss_trip_selector();
        }
        return;
    }

    // Pro V3.1 #12 Touch Lock Guard: ignore accidental screen taps (Hold SELECT 1s or hotkey to unlock)
    if (controls_is_touch_locked()) {
        return;
    }

    layout_config_t* cfg = layout_get_current();

    if (cfg->gravel_gui_enabled) {
        handle_gravel_gui_touch(touch);
        return;
    }

    // Check top tab bar
    if (touch.py < 28) {
        float tab_w = 320.0f / (float)TAB_COUNT;
        int clicked_tab = (int)(touch.px / tab_w);
        if (clicked_tab >= 0 && clicked_tab < TAB_COUNT) {
            s_active_tab = (bottom_tab_t)clicked_tab;
        }
        return;
    }

    switch (s_active_tab) {
        case TAB_GAUGES:
            if (touch.py >= 28 && touch.py <= 50) {
                layout_cycle_style();
            } else if (touch.py >= 52 && touch.py <= 74 && touch.px < 160) {
                cfg->units = (cfg->units == UNITS_IMPERIAL) ? UNITS_METRIC : UNITS_IMPERIAL;
                layout_save_to_sd();
            }
            // 4 Powertrain Diagnostics Toggles:
            else if (touch.py >= 146 && touch.py <= 170) {
                if (touch.px < 160) {
                    powertrain_health_toggle_shift_analyzer();
                } else {
                    powertrain_health_toggle_carbon_check();
                }
                layout_save_to_sd();
            } else if (touch.py >= 174 && touch.py <= 198) {
                if (touch.px < 160) {
                    powertrain_health_toggle_octane_meter();
                } else {
                    powertrain_health_toggle_cold_protection();
                }
                layout_save_to_sd();
            } else if (touch.py >= 202 && touch.py <= 226) {
                if (touch.px < 160) {
                    brake_thermal_toggle_enabled();
                } else {
                    battery_monitor_toggle();
                }
                layout_save_to_sd();
            }
            break;

        case TAB_NAVIGATION:
            if (touch.py >= 70 && touch.py <= 95) {
                if (touch.px < 160) {
                    if (g_nav.is_navigating) nav_cancel_route();
                    else nav_start_route_to(30.2672f, -97.7431f, "Home");
                } else {
                    nav_trigger_hotspot_ota_update("");
                }
            } else if (touch.py >= 96 && touch.py <= 119) {
                speed_limit_cycle_standard();
                layout_save_to_sd();
            } else if (touch.py >= 120 && touch.py <= 143) {
                if (touch.px < 160) {
                    nav_cycle_verbosity();
                } else {
                    nav_toggle_turn_speed_advisory();
                }
                layout_save_to_sd();
            } else if (touch.py >= 144 && touch.py <= 167) {
                if (touch.px < 160) {
                    nav_toggle_corner_advisory();
                } else {
                    nav_toggle_voice_prompts();
                }
                layout_save_to_sd();
            } else if (touch.py >= 168 && touch.py <= 192) {
                nav_toggle_accessibility_contrast();
                layout_save_to_sd();
            } else if (touch.py >= 194 && touch.py <= 215) {
                if (touch.px < 109) {
                    nav_toggle_perspective_3d_map();
                } else if (touch.px < 211) {
                    nav_toggle_speed_auto_zoom();
                } else {
                    dead_reckoning_toggle();
                }
                layout_save_to_sd();
            }
            break;

        case TAB_JUKEBOX_SYNTH:
            // Source Cycle Button (AUTO / SPOTIFY / SD LOCAL / BT PHONE)
            if (touch.py >= 24 && touch.py <= 44 && touch.px >= 216) {
                media_bridge_cycle_source_mode();
                layout_request_save_debounced();
            }
            // Row 1: Media Prev / Play / Next / Ducking
            else if (touch.py >= 50 && touch.py <= 70) {
                if (touch.px >= 10 && touch.px <= 64) audio_prev_track();
                else if (touch.px >= 70 && touch.px <= 144) audio_toggle_play_pause();
                else if (touch.px >= 150 && touch.px <= 204) audio_next_track();
                else if (touch.px >= 212 && touch.px <= 310) {
                    audio_toggle_ducking_enabled();
                    layout_request_save_debounced();
                }
            }
            // Row 2: Connected Media Opt-In Controls (SD Drop :8081 / Spotify Remote / Rescan SD)
            else if (touch.py >= 71 && touch.py <= 91) {
                if (touch.px >= 10 && touch.px <= 112) {
                    media_bridge_toggle_music_receiver();
                    layout_request_save_debounced();
                } else if (touch.px >= 116 && touch.px <= 218) {
                    media_bridge_toggle_spotify_remote();
                    layout_request_save_debounced();
                } else if (touch.px >= 222 && touch.px <= 310) {
                    audio_rescan_sd_music();
                }
            }
            // Row 2b: v3.2_Bluetooth Phone Audio, Calls, Mic A/B/C & Redial
            else if (touch.py >= 92 && touch.py <= 112) {
                if (touch.px >= 10 && touch.px <= 84) {
                    bt_bridge_toggle_audio_enabled();
                    layout_request_save_debounced();
                } else if (touch.px >= 87 && touch.px <= 161) {
                    bt_bridge_toggle_calls_enabled();
                    layout_request_save_debounced();
                } else if (touch.px >= 164 && touch.px <= 254) {
                    bt_bridge_cycle_mic_mode();
                    layout_request_save_debounced();
                } else if (touch.px >= 257 && touch.px <= 310) {
                    bt_bridge_redial();
                }
            }
            // Row 3: Master Synth Toggle & Tone Profile Cycle
            else if (touch.py >= 125 && touch.py <= 145 && touch.px <= 110) {
                synth_toggle_master();
                layout_request_save_debounced();
            }
            else if (touch.py >= 125 && touch.py <= 145 && touch.px >= 114) {
                synth_cycle_tone_mode();
                layout_request_save_debounced();
            }
            // 6-Layer Toggles Grid
            else if (touch.py >= 147 && touch.py <= 207) {
                int col = (touch.px < 160) ? 0 : 1;
                int row = (touch.py - 147) / 20;
                int idx = row * 2 + col;
                int layer_map[6] = { 0, 1, 2, 4, 5, 7 }; // Turbo, Pops, Shift, Flutter, Dogbox, Squeal
                if (idx >= 0 && idx < 6) {
                    synth_toggle_layer(layer_map[idx]);
                    layout_request_save_debounced();
                }
            }
            // Synth Volume
            else if (touch.py >= 209 && touch.py <= 232) {
                if (touch.px >= 100 && touch.px <= 140) synth_set_volume(g_synth.master_volume - 0.05f);
                else if (touch.px >= 205 && touch.px <= 245) synth_set_volume(g_synth.master_volume + 0.05f);
                layout_request_save_debounced();
            }
            break;

        case TAB_SAFETY_COACH:
            // Row 1 (y=42..64): Camera Radar | Tire Monitor
            if (touch.py >= 42 && touch.py <= 65) {
                if (touch.px < 160) safety_camera_toggle();
                else safety_tire_toggle();
                layout_request_save_debounced();
            }
            // Row 2 (y=67..89): Black Ice | Calibrate Tire
            else if (touch.py >= 67 && touch.py <= 90) {
                if (touch.px < 160) { env_toggle_black_ice(); layout_request_save_debounced(); }
                else safety_tire_start_calibration();
            }
            // Row 3 (y=92..114): Hypermiling Guy | Reset Trip Fuel $
            else if (touch.py >= 92 && touch.py <= 115) {
                if (touch.px < 160) { fuel_coach_toggle(); layout_request_save_debounced(); }
                else fuel_coach_reset_trip();
            }
            // Row 4 (y=117..139): #3 Auto-Reverse HUD | #11 Live Weather Fusion
            else if (touch.py >= 117 && touch.py <= 140) {
                if (touch.px < 160) reverse_hud_toggle();
                else media_bridge_toggle_live_weather();
                layout_request_save_debounced();
            }
            // Row 5 (y=142..164): Trip Summary | Parked Pin | Startup Trip Prompt
            else if (touch.py >= 142 && touch.py <= 165) {
                if (touch.px < 109) trip_summary_toggle();
                else if (touch.px <= 210) trip_summary_toggle_parked_pin();
                else trip_summary_toggle_startup_prompt();
                layout_request_save_debounced();
            }
            // Row 6 (y=168..192): Gas Price +/- & Grade Advisor
            else if (touch.py >= 168 && touch.py <= 193) {
                if (touch.px <= 60) fuel_coach_adjust_price(-0.05f);
                else if (touch.px >= 155 && touch.px <= 207) fuel_coach_adjust_price(+0.05f);
                else if (touch.px >= 210) env_toggle_grade_advisor();
                layout_request_save_debounced();
            }
            // Row 7 (y=196..220): Wi-Fi Gas $ | Pick Trip | Send Maps Pin (Phone + QR)
            else if (touch.py >= 196 && touch.py <= 222) {
                if (touch.px < 109) {
                    fuel_coach_update_price_wifi();
                    layout_request_save_debounced();
                } else if (touch.px <= 210) {
                    trip_summary_open_trip_selector();
                } else {
                    float lat = g_telemetry.values[PID_GPS_LATITUDE];
                    float lon = g_telemetry.values[PID_GPS_LONGITUDE];
                    bool  fix = (g_telemetry.values[PID_GPS_FIX_STATUS] >= 1.0f);
                    trip_summary_send_maps_pin_to_phone(lat, lon, fix, true);
                }
            }
            break;

        case TAB_MII_COPILOT:
            // Mode cycle
            if (touch.py >= 48 && touch.py <= 76 && touch.px <= 200) {
                mii_copilot_cycle_mode();
                layout_save_to_sd();
            }
            // Behavior toggles
            else if (touch.py >= 98 && touch.py <= 220) {
                int col = (touch.px < 160) ? 0 : 1;
                int row = (touch.py - 98) / 30;
                int idx = row * 2 + col;
                if (idx >= 0 && idx < 8) {
                    mii_copilot_toggle_behavior((mii_behavior_flags_t)(1 << idx));
                    layout_save_to_sd();
                }
            }
            break;

        case TAB_SERVICE:
            for (int i = 0; i < 5; i++) {
                float ry = 42.0f + (i * 23.0f);
                if (touch.py >= ry && touch.py <= (ry + 21.0f) && touch.px >= 225) {
                    maintenance_reset_service((service_item_id_t)i);
                }
            }
            // #6 Live OBD-II DTC Scanner Bar (y=160..183)
            if (touch.py >= 160 && touch.py <= 183) {
                if (touch.px <= 110) {
                    dtc_scanner_request_scan();
                } else if (touch.px <= 207) {
                    dtc_scanner_cycle_selection(+1);
                } else {
                    float cur_rpm = telemetry_get_value(PID_ENGINE_RPM, UNITS_IMPERIAL);
                    dtc_scanner_arm_clear(cur_rpm);
                }
            }
            break;

        case TAB_SCALE:
            for (int i = 0; i < 5; i++) {
                float sy = 50.0f + (i * 32.0f);
                if (touch.py >= sy && touch.py <= (sy + 26.0f)) {
                    if (touch.px >= 120 && touch.px <= 160) {
                        if (i == 0) layout_adjust_gauge_scale(-0.05f);
                        else if (i == 1) cfg->tile_scale -= 0.05f;
                        else if (i == 2) layout_adjust_text_scale(-0.05f);
                        else if (i == 3) layout_adjust_model_scale(-0.05f);
                        else if (i == 4) layout_adjust_shift_scale(-0.05f);
                        layout_request_save_debounced();
                    } else if (touch.px >= 240 && touch.px <= 280) {
                        if (i == 0) layout_adjust_gauge_scale(+0.05f);
                        else if (i == 1) cfg->tile_scale += 0.05f;
                        else if (i == 2) layout_adjust_text_scale(+0.05f);
                        else if (i == 3) layout_adjust_model_scale(+0.05f);
                        else if (i == 4) layout_adjust_shift_scale(+0.05f);
                        layout_request_save_debounced();
                    }
                }
            }
            // D.4 Split-Pane Left / Right selectors (Y=208..236)
            if (touch.py >= 208 && touch.py <= 236) {
                if (touch.px < 160) {
                    layout_cycle_split_left();
                } else {
                    layout_cycle_split_right();
                }
                layout_request_save_debounced();
            }
            break;

        case TAB_STYLES:
            if (touch.py >= 37 && touch.py <= 132) {
                int col = (touch.px < 160) ? 0 : 1;
                int row = (touch.py - 37) / 19;
                int idx = row * 2 + col;
                if (idx >= 0 && idx < THEME_COUNT) {
                    theme_set((dashboard_theme_id_t)idx);
                    layout_request_save_debounced();
                }
            }
            // #5 3-Slot Quick Drive Profiles Load (y=135..154)
            else if (touch.py >= 135 && touch.py <= 155) {
                int slot = (touch.px < 109) ? 0 : ((touch.px < 210) ? 1 : 2);
                drive_profiles_apply_slot(slot);
            }
            // #5 Save / Rename Profile (swkbd) + #4 Stealth Night Toggle (y=157..176)
            else if (touch.py >= 157 && touch.py <= 176) {
                if (touch.px < 109) {
                    drive_profiles_save_current_to_slot(g_drive_profiles.active_slot);
                } else if (touch.px < 210) {
                    drive_profiles_rename_slot_swkbd(g_drive_profiles.active_slot);
                } else {
                    day_night_toggle_stealth();
                    layout_request_save_debounced();
                }
            }
            // Row A (y=179..198): Auto D/N | Day | Ngt | #4 Stealth Auto-Prompt
            else if (touch.py >= 179 && touch.py <= 198) {
                if (touch.px < 84) {
                    day_night_toggle_enabled();
                    if (!day_night_is_enabled()) theme_set(cfg->theme);
                } else if (touch.px < 159) {
                    day_night_cycle_day_theme();
                } else if (touch.px < 234) {
                    day_night_cycle_night_theme();
                } else {
                    day_night_toggle_stealth_auto_prompt();
                }
                layout_request_save_debounced();
            }
            // Row B (y=201..221): Gravel GUI | 3D Depth | FL Alerts
            else if (touch.py >= 201 && touch.py <= 222) {
                if (touch.px < 109) layout_toggle_gravel_gui();
                else if (touch.px < 211) layout_toggle_stereo_3d_depth();
                else layout_toggle_driver_alerts_front_left();
                layout_request_save_debounced();
            }
            break;

        case TAB_CONTROLS: {
            int p = g_controls.editor_selected_page;
            ctrl_button_id_t btn = (ctrl_button_id_t)g_controls.editor_selected_btn;

            if (touch.py >= 30 && touch.py <= 52) {
                if (touch.px < 50) {
                    g_controls.editor_selected_page = (p + CTRL_MAX_PAGES - 1) % CTRL_MAX_PAGES;
                } else if (touch.px >= 270) {
                    g_controls.editor_selected_page = (p + 1) % CTRL_MAX_PAGES;
                }
            } else if (touch.py >= 56 && touch.py <= 78) {
                if (touch.px < 50) {
                    g_controls.editor_selected_btn = ((int)btn + CTRL_BTN_COUNT - 1) % CTRL_BTN_COUNT;
                } else if (touch.px >= 198 && touch.px <= 238) {
                    g_controls.editor_selected_btn = ((int)btn + 1) % CTRL_BTN_COUNT;
                } else if (touch.px >= 240) {
                    g_controls.capture_button_mode = !g_controls.capture_button_mode;
                }
            } else if (touch.py >= 82 && touch.py <= 108) {
                if (touch.px < 50) {
                    controls_cycle_binding(p, btn, -1);
                } else if (touch.px >= 270) {
                    controls_cycle_binding(p, btn, +1);
                }
            } else if (touch.py >= 112 && touch.py <= 134) {
                if (touch.px < 84) controls_set_binding(p, btn, ACTION_MUSIC_PLAY_PAUSE);
                else if (touch.px < 160) controls_set_binding(p, btn, ACTION_NAV_TOGGLE_MUTE);
                else if (touch.px < 236) controls_set_binding(p, btn, ACTION_TOGGLE_GRAVEL_GUI);
                else controls_set_binding(p, btn, ACTION_NONE);
                controls_save_to_sd();
            } else if (touch.py >= 179 && touch.py <= 201) {
                // Pro V3.1 #12: FL Tactile Clicks (Left) | Touch Lock (Right)
                if (touch.px < 160) {
                    synth_toggle_tactile_clicks();
                    if (synth_is_tactile_clicks_enabled()) synth_trigger_tactile_click();
                } else {
                    controls_toggle_touch_lock();
                }
                layout_request_save_debounced();
            } else if (touch.py >= 203 && touch.py <= 226) {
                if (touch.px < 160) {
                    controls_reset_page_defaults(p);
                    controls_save_to_sd();
                } else {
                    controls_save_to_sd();
                    snprintf(g_controls.last_action_toast, sizeof(g_controls.last_action_toast),
                             "SAVED: controls.cfg");
                    g_controls.toast_timestamp_ms = osGetTime();
                }
            }
            break;
        }

        case TAB_SHARE_QR:
            if (touch.py >= 50 && touch.py <= 82) {
                qr_manager_show_current_layout();
            } else if (touch.py >= 84 && touch.py <= 116) {
                qr_manager_import_from_file("sdmc:/3ds/jetta_telemetry_v3_2_bluetooth/import_qr.txt");
            } else if (touch.py >= 118 && touch.py <= 150) {
                qr_manager_start_scanner();
            } else if (touch.py >= 168 && touch.py <= 198) {
                if (touch.px < 160) {
                    config_sync_toggle();
                } else {
                    config_sync_toggle_persist();
                }
                layout_save_to_sd();
            }
            break;

        case TAB_POWER:
            if (touch.py >= 42 && touch.py <= 65) {
                power_saver_toggle();
            } else if (touch.py >= 67 && touch.py <= 89) {
                power_cycle_fps_limit();
            } else if (touch.py >= 91 && touch.py <= 167) {
                int col = (touch.px < 160) ? 0 : 1;
                int row = (touch.py - 91) / 19;
                int idx = row * 2 + col;
                if (idx >= 0 && idx < PWR_POLICY_COUNT) {
                    power_toggle_policy(idx);
                }
            } else if (touch.py >= 170 && touch.py <= 191) {
                // Pro V3.1 #1 RGB Hinge Notification LED Strip
                if (touch.px < 84) led_alerts_toggle_master();
                else if (touch.px < 159) led_alerts_toggle_alerts();
                else if (touch.px < 234) led_alerts_toggle_nav_cues();
                else led_alerts_toggle_shift_light();
                layout_request_save_debounced();
            } else if (touch.py >= 194 && touch.py <= 220) {
                if (touch.px < 160) {
                    hw_model_t next_hw = (g_power.hw_model == HW_MODEL_OLD_3DS) ? HW_MODEL_NEW_3DS : HW_MODEL_OLD_3DS;
                    power_select_hw_model(next_hw);
                } else {
                    trip_logger_toggle();
                }
            }
            break;

        default:
            break;
    }
}

void ui_handle_keys(u32 kDown, u32 kHeld) {
    // v3.2_Bluetooth Incoming Call Physical Hotkeys
    if (bt_bridge_is_ringing()) {
        if (kDown & KEY_A) {
            bt_bridge_answer_call();
            return;
        }
        if (kDown & KEY_B) {
            bt_bridge_decline_or_hangup();
            return;
        }
        if (kDown & KEY_Y) {
            bt_bridge_cycle_mic_mode();
            layout_request_save_debounced();
            return;
        }
    }
    // v3.2_Bluetooth Active Call Physical Hotkeys (Y ALWAYS switches Mic A/B/C LIVE mid-call)
    if (bt_bridge_is_in_call()) {
        if (kDown & KEY_Y) {
            bt_bridge_cycle_mic_mode();
            layout_request_save_debounced();
            return;
        }
        if (!s_call_hud_minimized) {
            if (kDown & KEY_X) {
                bt_bridge_toggle_mute();
                return;
            }
            if (kDown & KEY_B) {
                bt_bridge_decline_or_hangup();
                return;
            }
            if (kDown & KEY_DUP) {
                bt_bridge_adjust_volume(+0.10f);
                return;
            }
            if (kDown & KEY_DDOWN) {
                bt_bridge_adjust_volume(-0.10f);
                return;
            }
        }
    }
    if (g_power.low_battery_prompt_active) {
        if (kDown & KEY_A) {
            power_prompt_accept();
            return;
        }
        if (kDown & KEY_B) {
            power_prompt_dismiss();
            return;
        }
    }
    if (g_day_night.stealth_prompt_active) {
        if (kDown & KEY_A) {
            day_night_stealth_prompt_accept();
            layout_request_save_debounced();
            return;
        }
        if (kDown & KEY_B) {
            day_night_stealth_prompt_dismiss();
            return;
        }
    }
    if (trip_summary_is_startup_prompt_active() && (kDown & KEY_B)) {
        trip_summary_dismiss_trip_selector();
        return;
    }
    if (trip_summary_is_overlay_active()) {
        if (kDown & KEY_A) {
            float lat = g_telemetry.values[PID_GPS_LATITUDE];
            float lon = g_telemetry.values[PID_GPS_LONGITUDE];
            bool  fix = (g_telemetry.values[PID_GPS_FIX_STATUS] >= 1.0f);
            trip_summary_send_maps_pin_to_phone(lat, lon, fix, true);
            trip_summary_dismiss_overlay();
            return;
        }
        if (kDown & KEY_B) {
            trip_summary_dismiss_overlay();
            return;
        }
    }
    // Safe 2-Step OBD-II Mode 04 DTC Clear Confirmation (Press X + Y, works on-the-go)
    if (g_dtc_scanner.clear_armed && (kHeld & KEY_X) && (kHeld & KEY_Y)) {
        float cur_rpm = telemetry_get_value(PID_ENGINE_RPM, UNITS_IMPERIAL);
        dtc_scanner_confirm_clear(cur_rpm);
        return;
    }
    controls_handle_keys((int)s_active_tab, kDown, kHeld);
}
