#include "reverse_hud.h"
#include "telemetry.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

reverse_hud_state_t g_reverse_hud;
static C2D_TextBuf  s_rev_text_buf = NULL;

static void draw_rev_text(float x, float y, float z, float scale, u32 col, const char* str) {
    if (!s_rev_text_buf || !str) return;
    C2D_Text t;
    C2D_TextParse(&t, s_rev_text_buf, str);
    C2D_DrawText(&t, C2D_WithColor, x, y, z, scale, scale, col);
}

void reverse_hud_init(void) {
    memset(&g_reverse_hud, 0, sizeof(g_reverse_hud));
    // Per user preference #3: Auto-Reverse HUD is ON by default with full persistence
    g_reverse_hud.enabled = true;
    g_reverse_hud.active  = false;
    s_rev_text_buf = C2D_TextBufNew(1024);
}

void reverse_hud_cleanup(void) {
    if (s_rev_text_buf) {
        C2D_TextBufDelete(s_rev_text_buf);
        s_rev_text_buf = NULL;
    }
}

void reverse_hud_update(int current_gear, float steering_deg, float speed_mph, uint8_t doors_mask) {
    g_reverse_hud.steering_deg = steering_deg;
    g_reverse_hud.speed_mph    = speed_mph;
    g_reverse_hud.doors_mask   = doors_mask;
    g_reverse_hud.active       = (g_reverse_hud.enabled && current_gear == GEAR_REVERSE);
}

void reverse_hud_set_enabled(bool enabled) {
    g_reverse_hud.enabled = enabled;
    if (!enabled) g_reverse_hud.active = false;
}

void reverse_hud_toggle(void) {
    reverse_hud_set_enabled(!g_reverse_hud.enabled);
}

bool reverse_hud_is_enabled(void) {
    return g_reverse_hud.enabled;
}

bool reverse_hud_is_active(void) {
    return g_reverse_hud.active;
}

void reverse_hud_render_top(const theme_palette_t* pal) {
    if (!g_reverse_hud.active) return;
    if (s_rev_text_buf) C2D_TextBufClear(s_rev_text_buf);

    // Dark high-contrast reverse bay backdrop
    C2D_DrawRectSolid(0.0f, 0.0f, 0.40f, 400.0f, 240.0f, C2D_Color32(10, 14, 22, 255));
    C2D_DrawRectSolid(0.0f, 0.0f, 0.42f, 400.0f, 26.0f, C2D_Color32(180, 35, 35, 255));
    draw_rev_text(14.0f, 5.0f, 0.48f, 0.50f, C2D_Color32(255, 255, 255, 255),
                  "REVERSE ASSIST [R] - STEERING TRAJECTORY");

    // Top-down 2013 VW Jetta rear silhouette centered at top (x=200, rear bumper at y=86)
    float car_cx = 200.0f;
    float car_top = 34.0f;
    float car_w = 76.0f;
    float car_h = 52.0f;
    C2D_DrawRectSolid(car_cx - car_w * 0.5f, car_top, 0.44f, car_w, car_h, C2D_Color32(36, 48, 68, 255));
    C2D_DrawLine(car_cx - car_w * 0.5f, car_top + car_h, C2D_Color32(255, 80, 80, 255),
                 car_cx + car_w * 0.5f, car_top + car_h, C2D_Color32(255, 80, 80, 255), 3.0f, 0.46f);
    draw_rev_text(car_cx - 26.0f, car_top + 18.0f, 0.48f, 0.40f, C2D_Color32(220, 235, 255, 255), "JETTA");

    // Curved Ackermann wheel-path trajectories from G85 steering angle (-540..+540 deg)
    float norm_steer = g_reverse_hud.steering_deg / 540.0f;
    if (norm_steer < -1.0f) norm_steer = -1.0f;
    if (norm_steer >  1.0f) norm_steer =  1.0f;
    float curve_dx = norm_steer * 115.0f;

    float bumper_y = car_top + car_h;
    float half_track = car_w * 0.52f;
    const int segs = 12;

    for (int i = 0; i < segs; i++) {
        float t0 = (float)i / (float)segs;
        float t1 = (float)(i + 1) / (float)segs;

        float y0 = bumper_y + t0 * 140.0f;
        float y1 = bumper_y + t1 * 140.0f;
        float off0 = curve_dx * t0 * t0;
        float off1 = curve_dx * t1 * t1;
        float spread0 = half_track * (1.0f + t0 * 0.35f);
        float spread1 = half_track * (1.0f + t1 * 0.35f);

        u32 seg_col = (i < 3) ? C2D_Color32(255, 65, 65, 255) :
                      (i < 7) ? C2D_Color32(255, 195, 20, 255) :
                                C2D_Color32(40, 225, 110, 255);

        // Left wheel arc
        C2D_DrawLine(car_cx - spread0 + off0, y0, seg_col,
                     car_cx - spread1 + off1, y1, seg_col, 3.0f, 0.45f);
        // Right wheel arc
        C2D_DrawLine(car_cx + spread0 + off0, y0, seg_col,
                     car_cx + spread1 + off1, y1, seg_col, 3.0f, 0.45f);

        // Distance crossbars at 3ft (i=3), 6ft (i=7), 10ft (i=11)
        if (i == 3 || i == 7 || i == 11) {
            C2D_DrawLine(car_cx - spread1 + off1, y1, seg_col,
                         car_cx + spread1 + off1, y1, seg_col, 2.0f, 0.45f);
            const char* lbl = (i == 3) ? "3 FT" : (i == 7) ? "6 FT" : "10 FT";
            draw_rev_text(car_cx + spread1 + off1 + 6.0f, y1 - 7.0f, 0.48f, 0.34f, seg_col, lbl);
        }
    }

    // Left telemetry box: Steering angle & Speed
    char st_buf[48], sp_buf[32];
    snprintf(st_buf, sizeof(st_buf), "STEER: %+.0f deg", g_reverse_hud.steering_deg);
    snprintf(sp_buf, sizeof(sp_buf), "SPD: %.1f MPH", g_reverse_hud.speed_mph);
    draw_rev_text(12.0f, 44.0f, 0.48f, 0.40f, pal ? pal->text_primary : C2D_Color32(255, 255, 255, 255), st_buf);
    draw_rev_text(12.0f, 66.0f, 0.48f, 0.40f, C2D_Color32(0, 220, 255, 255), sp_buf);

    // Door / Trunk ajar warning badge
    if (g_reverse_hud.doors_mask != 0) {
        C2D_DrawRectSolid(10.0f, 100.0f, 0.46f, 118.0f, 34.0f, C2D_Color32(210, 30, 30, 255));
        draw_rev_text(16.0f, 104.0f, 0.48f, 0.36f, C2D_Color32(255, 255, 255, 255),
                      (g_reverse_hud.doors_mask & TRUNK_MASK) ? "TRUNK OPEN!" : "DOOR AJAR!");
        draw_rev_text(16.0f, 120.0f, 0.48f, 0.30f, C2D_Color32(255, 230, 120, 255), "CHECK CLEARANCE");
    }
}
