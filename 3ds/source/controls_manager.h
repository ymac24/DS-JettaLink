#ifndef CONTROLS_MANAGER_H
#define CONTROLS_MANAGER_H

#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CTRL_MAX_PAGES 11

typedef enum {
    CTRL_BTN_DPAD_UP = 0,
    CTRL_BTN_DPAD_DOWN,
    CTRL_BTN_DPAD_LEFT,
    CTRL_BTN_DPAD_RIGHT,
    CTRL_BTN_A,
    CTRL_BTN_B,
    CTRL_BTN_X,
    CTRL_BTN_Y,
    CTRL_BTN_L,
    CTRL_BTN_R,
    CTRL_BTN_ZL,
    CTRL_BTN_ZR,
    CTRL_BTN_CSTICK_UP,
    CTRL_BTN_CSTICK_DOWN,
    CTRL_BTN_CSTICK_LEFT,
    CTRL_BTN_CSTICK_RIGHT,
    CTRL_BTN_START,
    CTRL_BTN_SELECT,
    CTRL_BTN_COUNT
} ctrl_button_id_t;

// Cross-subsystem actions callable from any page
typedef enum {
    ACTION_NONE = 0,
    ACTION_MUSIC_PLAY_PAUSE,
    ACTION_MUSIC_NEXT_TRACK,
    ACTION_MUSIC_PREV_TRACK,
    ACTION_MUSIC_VOL_UP,
    ACTION_MUSIC_VOL_DOWN,
    ACTION_AUDIO_TOGGLE_DUCKING,
    ACTION_SYNTH_TOGGLE_MASTER,
    ACTION_SYNTH_CYCLE_TONE,
    ACTION_NAV_CYCLE_VERBOSITY,
    ACTION_NAV_TOGGLE_MUTE,
    ACTION_NAV_TOGGLE_TURN_SPEED,
    ACTION_NAV_TOGGLE_CORNER_ADV,
    ACTION_NAV_TOGGLE_ROUTE,
    ACTION_ALERT_DISMISS,
    ACTION_LAYOUT_NEXT,
    ACTION_LAYOUT_PREV,
    ACTION_SPLIT_LEFT_CYCLE,
    ACTION_SPLIT_RIGHT_CYCLE,
    ACTION_THEME_NEXT,
    ACTION_TOGGLE_GRAVEL_GUI,
    ACTION_TOGGLE_3D_DEPTH,
    ACTION_TAB_NEXT,
    ACTION_TAB_PREV,
    ACTION_TOGGLE_BLACK_ICE,
    ACTION_TOGGLE_GRADE_ADVISOR,
    ACTION_TOGGLE_CAMERAS,
    ACTION_TOGGLE_UNITS,
    ACTION_TOGGLE_3D_MAP,
    ACTION_TOGGLE_AUTO_ZOOM,
    ACTION_TOGGLE_AUTO_DAY_NIGHT,
    ACTION_TOGGLE_DEAD_RECKONING,
    ACTION_TOGGLE_CONFIG_SYNC,
    ACTION_TOGGLE_POWER_SAVER,
    ACTION_CYCLE_FPS_LIMIT,
    ACTION_TOGGLE_TRIP_LOGGER,
    ACTION_TOGGLE_STEALTH_MODE,
    ACTION_CYCLE_DRIVE_PROFILE,
    ACTION_TOGGLE_TOUCH_LOCK,
    ACTION_TOGGLE_LED_MASTER,
    ACTION_TOGGLE_REVERSE_HUD,
    ACTION_BT_ANSWER_HANGUP,
    ACTION_BT_DECLINE,
    ACTION_BT_MUTE_MIC,
    ACTION_BT_CYCLE_MIC_MODE,
    ACTION_COUNT
} ctrl_action_id_t;

typedef struct {
    ctrl_action_id_t page_map[CTRL_MAX_PAGES][CTRL_BTN_COUNT];
    int  editor_selected_page;
    int  editor_selected_btn;
    bool capture_button_mode;
    bool touch_lock_enabled;      // Pro V3.1 #12: STRICT DEFAULT OFF (Hold SELECT 1s to unlock)
    u64  select_hold_start_ms;
    char last_action_toast[64];
    uint32_t toast_timestamp_ms;
} controls_state_t;

void controls_init(void);
void controls_reset_all_defaults(void);
void controls_reset_page_defaults(int page_idx);
bool controls_load_from_sd(void);
bool controls_save_to_sd(void);

void controls_set_binding(int page_idx, ctrl_button_id_t btn, ctrl_action_id_t action);
ctrl_action_id_t controls_get_binding(int page_idx, ctrl_button_id_t btn);
void controls_cycle_binding(int page_idx, ctrl_button_id_t btn, int delta);
void controls_execute_action(ctrl_action_id_t action);
void controls_handle_keys(int active_page, u32 kDown, u32 kHeld);
void controls_update_touch_lock_hold(u32 kHeld);
void controls_set_touch_lock(bool locked);
void controls_toggle_touch_lock(void);
bool controls_is_touch_locked(void);

const char* controls_get_button_name(ctrl_button_id_t btn);
const char* controls_get_action_name(ctrl_action_id_t action);
const char* controls_get_page_name(int page_idx);

extern controls_state_t g_controls;

#ifdef __cplusplus
}
#endif

#endif // CONTROLS_MANAGER_H
