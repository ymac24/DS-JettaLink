#include "speed_limit.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

waze_speed_limit_state_t g_speed_limit;

static C2D_TextBuf s_waze_text_buf = NULL;

void speed_limit_init(void) {
    memset(&g_speed_limit, 0, sizeof(waze_speed_limit_state_t));
    g_speed_limit.enabled = true;
    g_speed_limit.source_mode = SPEED_LIMIT_SOURCE_AUTO;
    g_speed_limit.posted_limit_mph = 45;
    g_speed_limit.alert_state = SPEED_STATUS_LEGAL;
    strncpy(g_speed_limit.road_name, "Current Road", 31);

    if (!s_waze_text_buf) {
        s_waze_text_buf = C2D_TextBufNew(512);
    }
}

void speed_limit_cleanup(void) {
    if (s_waze_text_buf) {
        C2D_TextBufDelete(s_waze_text_buf);
        s_waze_text_buf = NULL;
    }
}

void speed_limit_toggle(void) {
    g_speed_limit.enabled = !g_speed_limit.enabled;
}

void speed_limit_set_manual(int limit_mph) {
    g_speed_limit.source_mode = SPEED_LIMIT_SOURCE_MANUAL;
    g_speed_limit.posted_limit_mph = limit_mph;
}

void speed_limit_set_auto(void) {
    g_speed_limit.source_mode = SPEED_LIMIT_SOURCE_AUTO;
}

void speed_limit_cycle_standard(void) {
    static const int limits[] = { 25, 35, 45, 55, 65, 70, 0 }; // 0 represents AUTO
    static int idx = 2; // Start at 45
    idx = (idx + 1) % 7;
    if (limits[idx] == 0) {
        g_speed_limit.source_mode = SPEED_LIMIT_SOURCE_AUTO;
    } else {
        g_speed_limit.source_mode = SPEED_LIMIT_SOURCE_MANUAL;
        g_speed_limit.posted_limit_mph = limits[idx];
    }
}

const waze_speed_limit_state_t* speed_limit_get_state(void) {
    return &g_speed_limit;
}

void speed_limit_update(float current_speed_mph, float gps_lat, float gps_lon) {
    if (!g_speed_limit.enabled) return;

    u32 now_ms = osGetTime();

    // Pulse animation timer for visual warning
    g_speed_limit.pulse_anim += 0.08f;
    if (g_speed_limit.pulse_anim > 6.28318f) g_speed_limit.pulse_anim -= 6.28318f;

    // Automatic Speed Limit Estimation (if in AUTO mode)
    if (g_speed_limit.source_mode == SPEED_LIMIT_SOURCE_AUTO) {
        // Road classification heuristics from cruising speed and location
        if (current_speed_mph > 62.0f) {
            g_speed_limit.posted_limit_mph = 65;
            strncpy(g_speed_limit.road_name, "Interstate / Hwy", 31);
        } else if (current_speed_mph > 48.0f) {
            g_speed_limit.posted_limit_mph = 55;
            strncpy(g_speed_limit.road_name, "State Highway", 31);
        } else if (current_speed_mph > 38.0f) {
            g_speed_limit.posted_limit_mph = 45;
            strncpy(g_speed_limit.road_name, "Arterial Parkway", 31);
        } else if (current_speed_mph > 28.0f) {
            g_speed_limit.posted_limit_mph = 35;
            strncpy(g_speed_limit.road_name, "City Avenue", 31);
        } else {
            g_speed_limit.posted_limit_mph = 25;
            strncpy(g_speed_limit.road_name, "Residential / Local", 31);
        }
    }

    // Delta calculation
    int cur_int_speed = (int)roundf(current_speed_mph);
    g_speed_limit.overspeed_delta_mph = cur_int_speed - g_speed_limit.posted_limit_mph;

    if (g_speed_limit.overspeed_delta_mph <= 0) {
        g_speed_limit.alert_state = SPEED_STATUS_LEGAL;
        g_speed_limit.audio_chime_triggered = false;
    } else if (g_speed_limit.overspeed_delta_mph < 5) {
        g_speed_limit.alert_state = SPEED_STATUS_CAUTION;
        g_speed_limit.audio_chime_triggered = false;
    } else {
        // 5+ MPH Over Speed Limit -> Waze Red Alert!
        g_speed_limit.alert_state = SPEED_STATUS_EXCEEDED;
        if (!g_speed_limit.audio_chime_triggered && (now_ms - g_speed_limit.last_chime_time > 8000)) {
            // Trigger alert chime once every 8 seconds
            g_speed_limit.audio_chime_triggered = true;
            g_speed_limit.last_chime_time = now_ms;
        }
    }
}

static void draw_waze_text(float x, float y, float scale, u32 color, const char* str) {
    if (!s_waze_text_buf) return;
    C2D_Text text;
    C2D_TextBufClear(s_waze_text_buf);
    C2D_TextParse(&text, s_waze_text_buf, str);
    C2D_TextOptimize(&text);
    C2D_DrawText(&text, C2D_WithColor, x, y, 0.95f, scale, scale, color);
}

void speed_limit_render_badge(float x, float y, float scale, float current_speed_mph) {
    if (!g_speed_limit.enabled) return;

    float sign_w = 46.0f * scale;
    float sign_h = 58.0f * scale;

    // Outer Glow / Pulse when speeding (Waze style)
    if (g_speed_limit.alert_state == SPEED_STATUS_EXCEEDED) {
        float pulse = (sinf(g_speed_limit.pulse_anim * 8.0f) * 0.5f) + 0.5f;
        u32 glow_col = C2D_Color32(255, 30, 30, (u8)(120 + pulse * 120));
        C2D_DrawRectSolid(x - 4.0f * scale, y - 4.0f * scale, 0.88f, sign_w + 8.0f * scale, sign_h + 8.0f * scale, glow_col);
    } else if (g_speed_limit.alert_state == SPEED_STATUS_CAUTION) {
        u32 yellow_glow = C2D_Color32(255, 190, 0, 140);
        C2D_DrawRectSolid(x - 2.0f * scale, y - 2.0f * scale, 0.88f, sign_w + 4.0f * scale, sign_h + 4.0f * scale, yellow_glow);
    }

    // Sign Outer Border (Black)
    C2D_DrawRectSolid(x, y, 0.89f, sign_w, sign_h, C2D_Color32(20, 20, 20, 255));

    // Sign Inner Face (White background or Flashing Red when speeding)
    u32 face_col = C2D_Color32(250, 250, 250, 255);
    u32 text_col = C2D_Color32(15, 15, 15, 255);

    if (g_speed_limit.alert_state == SPEED_STATUS_EXCEEDED) {
        float flash = sinf(g_speed_limit.pulse_anim * 6.0f);
        if (flash > 0.0f) {
            face_col = C2D_Color32(240, 25, 35, 255); // Flashing Red Face
            text_col = C2D_Color32(255, 255, 255, 255); // White Text
        }
    }

    float pad = 2.0f * scale;
    C2D_DrawRectSolid(x + pad, y + pad, 0.90f, sign_w - pad * 2.0f, sign_h - pad * 2.0f, face_col);

    // Inner Border Line
    float ib_pad = 4.0f * scale;
    C2D_DrawRectSolid(x + ib_pad, y + ib_pad, 0.91f, sign_w - ib_pad * 2.0f, sign_h - ib_pad * 2.0f, face_col);

    // "SPEED" and "LIMIT" Header Labels
    draw_waze_text(x + 7.0f * scale, y + 5.0f * scale, 0.26f * scale, text_col, "SPEED");
    draw_waze_text(x + 8.0f * scale, y + 14.0f * scale, 0.26f * scale, text_col, "LIMIT");

    // Big Bold Number
    char num_str[8];
    snprintf(num_str, sizeof(num_str), "%d", g_speed_limit.posted_limit_mph);
    float num_x = (g_speed_limit.posted_limit_mph >= 100) ? (x + 3.0f * scale) : (x + 7.0f * scale);
    draw_waze_text(num_x, y + 25.0f * scale, 0.62f * scale, text_col, num_str);

    // Delta / Over-Speed Pill (Right of the sign)
    if (g_speed_limit.alert_state != SPEED_STATUS_LEGAL) {
        float pill_x = x + sign_w + 6.0f * scale;
        float pill_y = y + 8.0f * scale;
        float pill_w = 48.0f * scale;
        float pill_h = 24.0f * scale;

        u32 pill_bg = (g_speed_limit.alert_state == SPEED_STATUS_EXCEEDED) ?
                      C2D_Color32(230, 30, 40, 255) : C2D_Color32(245, 175, 20, 255);

        C2D_DrawRectSolid(pill_x, pill_y, 0.92f, pill_w, pill_h, pill_bg);

        char delta_str[16];
        snprintf(delta_str, sizeof(delta_str), "+%d", g_speed_limit.overspeed_delta_mph);
        draw_waze_text(pill_x + 5.0f * scale, pill_y + 4.0f * scale, 0.40f * scale, C2D_Color32(255, 255, 255, 255), delta_str);
    }
}
