#include "mii_copilot.h"
#include <citro2d.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

mii_copilot_state_t g_mii;

void mii_copilot_init(void) {
    memset(&g_mii, 0, sizeof(mii_copilot_state_t));

    // Default mode: Inside wireframe car
    g_mii.mode = MII_MODE_INSIDE_CAR;

    // Enable all standard behaviors by default
    g_mii.behavior_mask = MII_BEHAVIOR_GFORCE_LEAN |
                          MII_BEHAVIOR_NAV_POINTER |
                          MII_BEHAVIOR_REDLINE_PANIC |
                          MII_BEHAVIOR_JUKEBOX_DANCE |
                          MII_BEHAVIOR_ECO_CHEER |
                          MII_BEHAVIOR_SLEEPY_NIGHT |
                          MII_BEHAVIOR_DOOR_BELT_NAG |
                          MII_BEHAVIOR_GREETING_WAVE |
                          MII_BEHAVIOR_LOOK_AROUND |
                          MII_BEHAVIOR_SHIFT_NOD;

    g_mii.expression = MII_EXPRESSION_HAPPY;
    g_mii.eye_open_ratio = 1.0f;
    g_mii.is_waving = true;
    g_mii.wave_timer = 150; // 3 seconds wave on startup
    strncpy(g_mii.speech_bubble, "Hello! 2.5L Ready!", 47);
    g_mii.speech_timer = 150;
}

void mii_copilot_cleanup(void) {
    // No dynamic memory required
}

void mii_copilot_set_mode(mii_placement_mode_t mode) {
    g_mii.mode = mode;
}

void mii_copilot_cycle_mode(void) {
    g_mii.mode = (mii_placement_mode_t)((g_mii.mode + 1) % 3);
}

void mii_copilot_toggle_behavior(mii_behavior_flags_t behavior) {
    g_mii.behavior_mask ^= behavior;
}

bool mii_copilot_has_behavior(mii_behavior_flags_t behavior) {
    return (g_mii.behavior_mask & behavior) != 0;
}

void mii_copilot_set_behavior_mask(uint32_t mask) {
    g_mii.behavior_mask = mask;
}

const mii_copilot_state_t* mii_copilot_get_state(void) {
    return &g_mii;
}

void mii_copilot_update(float lat_g, float lon_g, float speed_mph, float rpm,
                        int nav_turn_direction, bool music_playing,
                        uint8_t doors_mask, bool seatbelt_latched, bool headlights_on,
                        int hour_of_day, float dt_sec) {
    if (g_mii.mode == MII_MODE_OFF) return;

    if (dt_sec <= 0.0f || dt_sec > 0.5f) dt_sec = 0.02f;
    g_mii.anim_timer += dt_sec;

    // Reset baseline target poses
    float target_roll = 0.0f;
    float target_pitch = 0.0f;
    float target_yaw = 0.0f;
    float target_arm_l = 0.0f;
    float target_arm_r = 0.0f;
    float target_mouth = 0.0f;
    float target_eye = 1.0f;
    mii_expression_t target_expr = MII_EXPRESSION_NEUTRAL;

    // ----------------------------------------------------
    // Behavior 8: Startup & Shutdown Greeting Wave
    // ----------------------------------------------------
    if (g_mii.behavior_mask & MII_BEHAVIOR_GREETING_WAVE) {
        if (g_mii.wave_timer > 0) {
            g_mii.wave_timer--;
            target_arm_r = 60.0f + sinf(g_mii.anim_timer * 12.0f) * 35.0f;
            target_expr = MII_EXPRESSION_HAPPY;
            target_mouth = 0.4f;
        }
    }

    // ----------------------------------------------------
    // Behavior 7: Door Open & Seatbelt Nag
    // ----------------------------------------------------
    if (g_mii.behavior_mask & MII_BEHAVIOR_DOOR_BELT_NAG) {
        if ((doors_mask != 0 && speed_mph > 2.0f) || (!seatbelt_latched && speed_mph > 10.0f)) {
            target_expr = MII_EXPRESSION_ANNOYED;
            target_arm_l = 45.0f + sinf(g_mii.anim_timer * 8.0f) * 20.0f;
            target_mouth = 0.6f;
            if (g_mii.speech_timer == 0) {
                if (doors_mask != 0) strncpy(g_mii.speech_bubble, "Close the door!", 47);
                else strncpy(g_mii.speech_bubble, "Buckle your seatbelt!", 47);
                g_mii.speech_timer = 120;
            }
        }
    }

    // ----------------------------------------------------
    // Behavior 3: High RPM & Speeding Panic
    // ----------------------------------------------------
    if (g_mii.behavior_mask & MII_BEHAVIOR_REDLINE_PANIC) {
        if (rpm > 5500.0f || speed_mph > 85.0f) {
            target_expr = MII_EXPRESSION_PANIC;
            target_arm_l = 85.0f + sinf(g_mii.anim_timer * 16.0f) * 15.0f;
            target_arm_r = 85.0f + cosf(g_mii.anim_timer * 16.0f) * 15.0f;
            target_mouth = 0.9f;
            target_pitch = 10.0f + sinf(g_mii.anim_timer * 20.0f) * 5.0f;
        }
    }

    // ----------------------------------------------------
    // Behavior 2: Navigation Direction Pointer
    // ----------------------------------------------------
    if (g_mii.behavior_mask & MII_BEHAVIOR_NAV_POINTER) {
        if (nav_turn_direction < 0) { // Turn Left
            target_arm_l = 70.0f;
            target_yaw = -25.0f;
        } else if (nav_turn_direction > 0) { // Turn Right
            target_arm_r = 70.0f;
            target_yaw = 25.0f;
        }
    }

    // ----------------------------------------------------
    // Behavior 4: Jukebox Music Dancing
    // ----------------------------------------------------
    if ((g_mii.behavior_mask & MII_BEHAVIOR_JUKEBOX_DANCE) && music_playing) {
        float beat = sinf(g_mii.anim_timer * 8.0f);
        target_pitch += beat * 8.0f;
        target_roll += cosf(g_mii.anim_timer * 4.0f) * 10.0f;
        if (target_expr == MII_EXPRESSION_NEUTRAL) {
            target_expr = MII_EXPRESSION_HAPPY;
        }
    }

    // ----------------------------------------------------
    // Behavior 1: G-Force Lateral & Longitudinal Lean
    // ----------------------------------------------------
    if (g_mii.behavior_mask & MII_BEHAVIOR_GFORCE_LEAN) {
        // Lateral G rolls body into turn (or outward with inertia)
        target_roll += -lat_g * 22.0f;
        if (target_roll > 28.0f) target_roll = 28.0f;
        if (target_roll < -28.0f) target_roll = -28.0f;

        // Lon G dips forward on braking, squats back on acceleration
        target_pitch += -lon_g * 18.0f;
        if (target_pitch > 20.0f) target_pitch = 20.0f;
        if (target_pitch < -20.0f) target_pitch = -20.0f;
    }

    // ----------------------------------------------------
    // Behavior 6: Sleepy Night Drive
    // ----------------------------------------------------
    if (g_mii.behavior_mask & MII_BEHAVIOR_SLEEPY_NIGHT) {
        if (headlights_on && (hour_of_day >= 22 || hour_of_day <= 5)) {
            target_eye = 0.3f;
            target_pitch += 8.0f;
            if (fmodf(g_mii.anim_timer, 8.0f) < 2.0f) { // Yawn
                target_mouth = 0.8f;
                target_eye = 0.0f;
                target_expr = MII_EXPRESSION_SLEEPY;
            }
        }
    }

    // Natural Eye Blink
    if (fmodf(g_mii.anim_timer, 4.0f) < 0.15f) {
        target_eye = 0.0f;
    }

    // Smoothly interpolate current angles toward target poses
    float lerp_rate = dt_sec * 8.0f;
    if (lerp_rate > 1.0f) lerp_rate = 1.0f;

    g_mii.body_roll_deg += (target_roll - g_mii.body_roll_deg) * lerp_rate;
    g_mii.body_pitch_deg += (target_pitch - g_mii.body_pitch_deg) * lerp_rate;
    g_mii.head_yaw_deg += (target_yaw - g_mii.head_yaw_deg) * lerp_rate;
    g_mii.left_arm_angle_deg += (target_arm_l - g_mii.left_arm_angle_deg) * lerp_rate;
    g_mii.right_arm_angle_deg += (target_arm_r - g_mii.right_arm_angle_deg) * lerp_rate;
    g_mii.eye_open_ratio += (target_eye - g_mii.eye_open_ratio) * lerp_rate;
    g_mii.mouth_open_ratio += (target_mouth - g_mii.mouth_open_ratio) * lerp_rate;
    g_mii.expression = target_expr;

    if (g_mii.speech_timer > 0) g_mii.speech_timer--;
}

// Draw procedural stylized 3DS Mii Avatar
static void draw_mii_avatar(float x, float y, float scale, const mii_copilot_state_t* mii) {
    u32 clr_skin = C2D_Color32(255, 218, 185, 255);
    u32 clr_hair = C2D_Color32(60, 40, 20, 255);
    u32 clr_shirt = C2D_Color32(0, 120, 215, 255); // VW Blue shirt
    u32 clr_eye = C2D_Color32(20, 20, 20, 255);
    u32 clr_mouth = C2D_Color32(180, 50, 50, 255);

    float roll_rad = mii->body_roll_deg * (3.14159f / 180.0f);
    float cos_r = cosf(roll_rad);
    float sin_r = sinf(roll_rad);

    // 1. Torso / Shirt
    float torso_w = 26.0f * scale;
    float torso_h = 24.0f * scale;
    C2D_DrawRectSolid(x - torso_w * 0.5f, y + 8.0f * scale, 0.45f, torso_w, torso_h, clr_shirt);

    // 2. Left and Right Arms
    float arm_len = 16.0f * scale;
    float arm_w = 6.0f * scale;
    float l_arm_ang = (mii->left_arm_angle_deg - 20.0f) * (3.14159f / 180.0f);
    float r_arm_ang = (mii->right_arm_angle_deg - 20.0f) * (3.14159f / 180.0f);

    // Left Arm
    float lx2 = (x - torso_w * 0.5f) - arm_len * sinf(l_arm_ang);
    float ly2 = (y + 12.0f * scale) - arm_len * cosf(l_arm_ang);
    C2D_DrawLine(x - torso_w * 0.5f, y + 12.0f * scale, clr_shirt, lx2, ly2, clr_skin, arm_w, 0.46f);

    // Right Arm
    float rx2 = (x + torso_w * 0.5f) + arm_len * sinf(r_arm_ang);
    float ry2 = (y + 12.0f * scale) - arm_len * cosf(r_arm_ang);
    C2D_DrawLine(x + torso_w * 0.5f, y + 12.0f * scale, clr_shirt, rx2, ry2, clr_skin, arm_w, 0.46f);

    // 3. Head (Transformed by G-force roll and pitch)
    float head_cx = x + sin_r * (12.0f * scale);
    float head_cy = (y - 8.0f * scale) + (mii->body_pitch_deg * 0.4f * scale);
    float head_radius = 16.0f * scale;
    C2D_DrawCircleSolid(head_cx, head_cy, 0.47f, head_radius, clr_skin);

    // 4. Hair (Curved swoop)
    C2D_DrawCircleSolid(head_cx, head_cy - 6.0f * scale, 0.48f, head_radius * 0.95f, clr_hair);
    C2D_DrawCircleSolid(head_cx - 4.0f * scale, head_cy - 4.0f * scale, 0.485f, head_radius * 0.65f, clr_hair);

    // 5. Eyes
    float eye_h = 4.0f * scale * mii->eye_open_ratio;
    if (eye_h < 1.0f) eye_h = 1.0f;
    float eye_spacing = 6.0f * scale;
    float eye_y = head_cy - 1.0f * scale;

    C2D_DrawRectSolid(head_cx - eye_spacing - 2.0f * scale, eye_y, 0.49f, 4.0f * scale, eye_h, clr_eye);
    C2D_DrawRectSolid(head_cx + eye_spacing - 2.0f * scale, eye_y, 0.49f, 4.0f * scale, eye_h, clr_eye);

    // 6. Mouth (Animated open ratio)
    float mouth_w = 8.0f * scale;
    float mouth_h = (2.0f + mii->mouth_open_ratio * 6.0f) * scale;
    float mouth_y = head_cy + 7.0f * scale;
    C2D_DrawRectSolid(head_cx - mouth_w * 0.5f, mouth_y, 0.49f, mouth_w, mouth_h, clr_mouth);
}

void mii_copilot_render_top(float car_center_x, float car_center_y, float car_scale) {
    if (g_mii.mode == MII_MODE_OFF) return;

    if (g_mii.mode == MII_MODE_INSIDE_CAR) {
        // Seated inside the 3D car cockpit on the top screen
        float mii_x = car_center_x - 12.0f * car_scale; // Driver seat position
        float mii_y = car_center_y - 6.0f * car_scale;
        draw_mii_avatar(mii_x, mii_y, car_scale * 0.75f, &g_mii);
    } else if (g_mii.mode == MII_MODE_OUTSIDE_CAR) {
        // Corner dashboard buddy overlay (Top-right of top screen)
        draw_mii_avatar(360.0f, 42.0f, 1.0f, &g_mii);
    }
}

void mii_copilot_render_bottom_preview(float x, float y, float scale) {
    draw_mii_avatar(x, y, scale, &g_mii);
}
