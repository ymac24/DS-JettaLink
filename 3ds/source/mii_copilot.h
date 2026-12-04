#ifndef MII_COPILOT_H
#define MII_COPILOT_H

#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Placement Options
typedef enum {
    MII_MODE_INSIDE_CAR  = 0, // Seated inside the 3D wireframe car chassis
    MII_MODE_OUTSIDE_CAR = 1, // Corner dashboard buddy overlay
    MII_MODE_OFF         = 2  // Completely disabled
} mii_placement_mode_t;

// 8+ Selectable Behaviors (Bitmask)
typedef enum {
    MII_BEHAVIOR_GFORCE_LEAN    = (1 << 0), // 1. Leans into turns with lateral G-forces
    MII_BEHAVIOR_NAV_POINTER    = (1 << 1), // 2. Points left/right arm towards upcoming GPS turn
    MII_BEHAVIOR_REDLINE_PANIC  = (1 << 2), // 3. Panics/screams at high RPM (>5500) or high speed
    MII_BEHAVIOR_JUKEBOX_DANCE  = (1 << 3), // 4. Bobs head and dances to Jukebox music playback
    MII_BEHAVIOR_ECO_CHEER      = (1 << 4), // 5. Smiles / thumbs-up when driving smoothly (>28 MPG)
    MII_BEHAVIOR_SLEEPY_NIGHT   = (1 << 5), // 6. Yawns, blinks, slumps during late night cruising
    MII_BEHAVIOR_DOOR_BELT_NAG  = (1 << 6), // 7. Points anxiously at open doors or unbuckled belt
    MII_BEHAVIOR_GREETING_WAVE  = (1 << 7), // 8. Enthusiastic wave on ignition ON / shutdown
    MII_BEHAVIOR_LOOK_AROUND    = (1 << 8), // 9. Idle scanning / natural head looking
    MII_BEHAVIOR_SHIFT_NOD      = (1 << 9)  // 10. Head nod on transmission gear shift
} mii_behavior_flags_t;

#define MII_BEHAVIOR_ALL (0x3FF)

// Mii Visual Expression
typedef enum {
    MII_EXPRESSION_NEUTRAL = 0,
    MII_EXPRESSION_HAPPY,
    MII_EXPRESSION_PANIC,
    MII_EXPRESSION_SLEEPY,
    MII_EXPRESSION_ANNOYED,
    MII_EXPRESSION_WINK
} mii_expression_t;

typedef struct {
    mii_placement_mode_t mode;
    uint32_t behavior_mask; // Enabled behaviors bitmask

    // 3D/2D Pose and Skeletal Angles
    float head_yaw_deg;       // Left / Right rotation
    float head_pitch_deg;     // Up / Down tilt
    float body_roll_deg;      // Lateral lean from G-forces
    float body_pitch_deg;     // Longitudinal dive/squat
    float left_arm_angle_deg; // Arm elevation for pointing / waving
    float right_arm_angle_deg;
    float eye_open_ratio;     // 1.0 = wide open, 0.0 = closed/blink
    float mouth_open_ratio;   // Talking / shouting

    mii_expression_t expression;

    // Animation Timers & States
    float anim_timer;
    uint32_t wave_timer;
    bool is_waving;
    char speech_bubble[48];
    uint32_t speech_timer;
} mii_copilot_state_t;

void mii_copilot_init(void);
void mii_copilot_cleanup(void);
void mii_copilot_update(float lat_g, float lon_g, float speed_mph, float rpm,
                        int nav_turn_direction, bool music_playing,
                        uint8_t doors_mask, bool seatbelt_latched, bool headlights_on,
                        int hour_of_day, float dt_sec);

// Configuration API
void mii_copilot_set_mode(mii_placement_mode_t mode);
void mii_copilot_cycle_mode(void);
void mii_copilot_toggle_behavior(mii_behavior_flags_t behavior);
bool mii_copilot_has_behavior(mii_behavior_flags_t behavior);
void mii_copilot_set_behavior_mask(uint32_t mask);

// Rendering
void mii_copilot_render_top(float car_center_x, float car_center_y, float car_scale);
void mii_copilot_render_bottom_preview(float x, float y, float scale);

const mii_copilot_state_t* mii_copilot_get_state(void);

extern mii_copilot_state_t g_mii;

#ifdef __cplusplus
}
#endif

#endif // MII_COPILOT_H
