#include "controls_manager.h"
#include "ui.h"
#include "layout_manager.h"
#include "audio_player.h"
#include "sound_synth.h"
#include "navigation.h"
#include "safety_monitor.h"
#include "env_grade_advisor.h"
#include "theme.h"
#include "dead_reckoning.h"
#include "day_night_adapter.h"
#include "battery_monitor.h"
#include "config_sync_server.h"
#include "power_manager.h"
#include "trip_logger.h"
#include "drive_profiles.h"
#include "led_alerts.h"
#include "reverse_hud.h"
#include "trip_summary.h"
#include "bt_bridge.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CONTROLS_CONFIG_PATH "sdmc:/3ds/jetta_telemetry_v3_2_bluetooth/controls.cfg"

controls_state_t g_controls;
static nav_verbosity_t s_last_unmuted_verbosity = NAV_VERBOSITY_DETAILED;

static const u32 s_hw_key_masks[CTRL_BTN_COUNT] = {
    KEY_DUP,
    KEY_DDOWN,
    KEY_DLEFT,
    KEY_DRIGHT,
    KEY_A,
    KEY_B,
    KEY_X,
    KEY_Y,
    KEY_L,
    KEY_R,
    KEY_ZL,
    KEY_ZR,
    KEY_CSTICK_UP,
    KEY_CSTICK_DOWN,
    KEY_CSTICK_LEFT,
    KEY_CSTICK_RIGHT,
    KEY_START,
    KEY_SELECT
};

static const char* s_button_names[CTRL_BTN_COUNT] = {
    "D-Pad Up",
    "D-Pad Down",
    "D-Pad Left",
    "D-Pad Right",
    "A Button",
    "B Button",
    "X Button",
    "Y Button",
    "L Shoulder",
    "R Shoulder",
    "ZL Trigger",
    "ZR Trigger",
    "C-Stick Up",
    "C-Stick Down",
    "C-Stick Left",
    "C-Stick Right",
    "START",
    "SELECT"
};

static const char* s_action_names[ACTION_COUNT] = {
    "[None] Unbound",
    "[MUSIC] Play / Pause",
    "[MUSIC] Next Track",
    "[MUSIC] Prev Track",
    "[MUSIC] Volume Up",
    "[MUSIC] Volume Down",
    "[AUDIO] Toggle Ducking",
    "[SYNTH] Master Toggle",
    "[SYNTH] Cycle Engine Tone",
    "[NAV] Cycle Verbosity",
    "[NAV] Toggle Mute",
    "[NAV] Toggle Turn Speed",
    "[NAV] Toggle Corner Adv",
    "[NAV] Start / Cancel Route",
    "[ALERT] Dismiss Banners",
    "[DISP] Next Layout",
    "[DISP] Prev Layout",
    "[SPLIT] Cycle Left Pane",
    "[SPLIT] Cycle Right Pane",
    "[DISP] Next Theme",
    "[UI] Toggle Gravel GUI",
    "[3D] Toggle Depth Layers",
    "[TAB] Next Bottom Page",
    "[TAB] Prev Bottom Page",
    "[SAFE] Toggle Black Ice",
    "[SAFE] Toggle Grade/Gear",
    "[SAFE] Toggle Cameras",
    "[DISP] Toggle MPH / kmh",
    "[NAV] Toggle 3D Cam",
    "[NAV] Toggle Auto-Zoom",
    "[UI] Toggle Auto D/N",
    "[NAV] Toggle Dead-Reck",
    "[NET] Toggle Config Sync",
    "[PWR] Toggle Power Saver",
    "[PWR] Cycle FPS/UPS Cap",
    "[LOG] Toggle Blackbox",
    "[UI] Toggle Stealth Night",
    "[PROF] Cycle Drive Profile",
    "[UI] Toggle Touch Lock",
    "[LED] Toggle RGB Hinge LED",
    "[REV] Toggle Auto-Reverse",
    "[BT] Answer / Hangup Call",
    "[BT] Decline Call",
    "[BT] Mute / Unmute Mic",
    "[BT] Cycle Mic (3DS/ESP/Ph)"
};

static const char* s_page_names[CTRL_MAX_PAGES] = {
    "GAUGES",
    "NAVIGATION",
    "AUDIO/SYNTH",
    "SAFETY",
    "MII COPILOT",
    "SERVICE",
    "SCALE",
    "STYLES",
    "CONTROLS",
    "QR SHARE",
    "POWER"
};

const char* controls_get_button_name(ctrl_button_id_t btn) {
    if (btn >= 0 && btn < CTRL_BTN_COUNT) return s_button_names[btn];
    return "Unknown";
}

const char* controls_get_action_name(ctrl_action_id_t action) {
    if (action >= 0 && action < ACTION_COUNT) return s_action_names[action];
    return "Unknown";
}

const char* controls_get_page_name(int page_idx) {
    if (page_idx >= 0 && page_idx < CTRL_MAX_PAGES) return s_page_names[page_idx];
    return "Page";
}

void controls_reset_page_defaults(int page_idx) {
    if (page_idx < 0 || page_idx >= CTRL_MAX_PAGES) return;
    for (int b = 0; b < CTRL_BTN_COUNT; b++) {
        g_controls.page_map[page_idx][b] = ACTION_NONE;
    }

    // Shared baseline ergonomic shortcuts across pages
    g_controls.page_map[page_idx][CTRL_BTN_L]            = ACTION_MUSIC_PREV_TRACK;
    g_controls.page_map[page_idx][CTRL_BTN_R]            = ACTION_MUSIC_NEXT_TRACK;
    g_controls.page_map[page_idx][CTRL_BTN_ZL]           = ACTION_TAB_PREV;
    g_controls.page_map[page_idx][CTRL_BTN_ZR]           = ACTION_TAB_NEXT;
    g_controls.page_map[page_idx][CTRL_BTN_DPAD_LEFT]    = ACTION_LAYOUT_PREV;
    g_controls.page_map[page_idx][CTRL_BTN_DPAD_RIGHT]   = ACTION_LAYOUT_NEXT;
    g_controls.page_map[page_idx][CTRL_BTN_DPAD_UP]      = ACTION_NAV_CYCLE_VERBOSITY;
    g_controls.page_map[page_idx][CTRL_BTN_DPAD_DOWN]    = ACTION_TOGGLE_GRAVEL_GUI;
    g_controls.page_map[page_idx][CTRL_BTN_CSTICK_UP]    = ACTION_MUSIC_VOL_UP;
    g_controls.page_map[page_idx][CTRL_BTN_CSTICK_DOWN]  = ACTION_MUSIC_VOL_DOWN;
    g_controls.page_map[page_idx][CTRL_BTN_CSTICK_LEFT]  = ACTION_SPLIT_LEFT_CYCLE;
    g_controls.page_map[page_idx][CTRL_BTN_CSTICK_RIGHT] = ACTION_SPLIT_RIGHT_CYCLE;
    g_controls.page_map[page_idx][CTRL_BTN_START]        = ACTION_LAYOUT_NEXT;
    g_controls.page_map[page_idx][CTRL_BTN_SELECT]       = ACTION_THEME_NEXT;

    // Per-page tailored cross-subsystem actions
    switch (page_idx) {
        case TAB_NAVIGATION:
            // Cross-subsystem highlight: Play/Pause music directly while on Navigation!
            g_controls.page_map[page_idx][CTRL_BTN_A]  = ACTION_MUSIC_PLAY_PAUSE;
            g_controls.page_map[page_idx][CTRL_BTN_B]  = ACTION_NAV_TOGGLE_MUTE;
            g_controls.page_map[page_idx][CTRL_BTN_X]  = ACTION_NAV_TOGGLE_TURN_SPEED;
            g_controls.page_map[page_idx][CTRL_BTN_Y]  = ACTION_NAV_TOGGLE_ROUTE;
            g_controls.page_map[page_idx][CTRL_BTN_ZL] = ACTION_ALERT_DISMISS;
            break;

        case TAB_GAUGES:
            g_controls.page_map[page_idx][CTRL_BTN_A] = ACTION_MUSIC_PLAY_PAUSE;
            g_controls.page_map[page_idx][CTRL_BTN_B] = ACTION_ALERT_DISMISS;
            g_controls.page_map[page_idx][CTRL_BTN_X] = ACTION_SPLIT_RIGHT_CYCLE;
            g_controls.page_map[page_idx][CTRL_BTN_Y] = ACTION_TOGGLE_UNITS;
            break;

        case TAB_JUKEBOX_SYNTH:
            g_controls.page_map[page_idx][CTRL_BTN_A] = ACTION_MUSIC_PLAY_PAUSE;
            g_controls.page_map[page_idx][CTRL_BTN_B] = ACTION_AUDIO_TOGGLE_DUCKING;
            g_controls.page_map[page_idx][CTRL_BTN_X] = ACTION_SYNTH_TOGGLE_MASTER;
            g_controls.page_map[page_idx][CTRL_BTN_Y] = ACTION_SYNTH_CYCLE_TONE;
            break;

        case TAB_SAFETY_COACH:
            g_controls.page_map[page_idx][CTRL_BTN_A] = ACTION_TOGGLE_BLACK_ICE;
            g_controls.page_map[page_idx][CTRL_BTN_B] = ACTION_ALERT_DISMISS;
            g_controls.page_map[page_idx][CTRL_BTN_X] = ACTION_TOGGLE_GRADE_ADVISOR;
            g_controls.page_map[page_idx][CTRL_BTN_Y] = ACTION_TOGGLE_CAMERAS;
            break;

        case TAB_STYLES:
        case TAB_SCALE:
            g_controls.page_map[page_idx][CTRL_BTN_A] = ACTION_TOGGLE_GRAVEL_GUI;
            g_controls.page_map[page_idx][CTRL_BTN_B] = ACTION_TOGGLE_3D_DEPTH;
            g_controls.page_map[page_idx][CTRL_BTN_X] = ACTION_SPLIT_LEFT_CYCLE;
            g_controls.page_map[page_idx][CTRL_BTN_Y] = ACTION_SPLIT_RIGHT_CYCLE;
            break;

        case TAB_CONTROLS:
            // Avoid intercepting A/B/X/Y/D-Pad awkwardly unless bound
            g_controls.page_map[page_idx][CTRL_BTN_A] = ACTION_MUSIC_PLAY_PAUSE;
            g_controls.page_map[page_idx][CTRL_BTN_B] = ACTION_NONE;
            g_controls.page_map[page_idx][CTRL_BTN_X] = ACTION_TOGGLE_GRAVEL_GUI;
            g_controls.page_map[page_idx][CTRL_BTN_Y] = ACTION_ALERT_DISMISS;
            break;

        case TAB_POWER:
            g_controls.page_map[page_idx][CTRL_BTN_A] = ACTION_TOGGLE_POWER_SAVER;
            g_controls.page_map[page_idx][CTRL_BTN_B] = ACTION_ALERT_DISMISS;
            g_controls.page_map[page_idx][CTRL_BTN_X] = ACTION_MUSIC_PLAY_PAUSE;
            g_controls.page_map[page_idx][CTRL_BTN_Y] = ACTION_NAV_TOGGLE_MUTE;
            break;

        default:
            g_controls.page_map[page_idx][CTRL_BTN_A] = ACTION_MUSIC_PLAY_PAUSE;
            g_controls.page_map[page_idx][CTRL_BTN_B] = ACTION_ALERT_DISMISS;
            g_controls.page_map[page_idx][CTRL_BTN_X] = ACTION_NAV_TOGGLE_MUTE;
            g_controls.page_map[page_idx][CTRL_BTN_Y] = ACTION_TOGGLE_GRAVEL_GUI;
            break;
    }
}

void controls_reset_all_defaults(void) {
    for (int p = 0; p < CTRL_MAX_PAGES; p++) {
        controls_reset_page_defaults(p);
    }
}

void controls_init(void) {
    memset(&g_controls, 0, sizeof(g_controls));
    g_controls.editor_selected_page = TAB_NAVIGATION;
    g_controls.editor_selected_btn = CTRL_BTN_A;
    g_controls.capture_button_mode = false;
    g_controls.touch_lock_enabled  = false; // Pro V3.1 #12: STRICT DEFAULT OFF
    g_controls.select_hold_start_ms = 0;
    controls_reset_all_defaults();
    controls_load_from_sd();
}

bool controls_load_from_sd(void) {
    FILE* f = fopen(CONTROLS_CONFIG_PATH, "r");
    if (!f) return false;

    char line[96];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
        int p = 0, b = 0, a = 0;
        if (sscanf(line, "bind=%d:%d=%d", &p, &b, &a) == 3) {
            if (p >= 0 && p < CTRL_MAX_PAGES &&
                b >= 0 && b < CTRL_BTN_COUNT &&
                a >= 0 && a < ACTION_COUNT) {
                g_controls.page_map[p][b] = (ctrl_action_id_t)a;
            }
        }
    }
    fclose(f);
    return true;
}

bool controls_save_to_sd(void) {
    FILE* f = fopen(CONTROLS_CONFIG_PATH, "w");
    if (!f) return false;

    fprintf(f, "# Jetta 3DS Telemetry Pro V2.4 Per-Page Control Bindings\n");
    for (int p = 0; p < CTRL_MAX_PAGES; p++) {
        for (int b = 0; b < CTRL_BTN_COUNT; b++) {
            fprintf(f, "bind=%d:%d=%d\n", p, b, (int)g_controls.page_map[p][b]);
        }
    }
    fclose(f);
    return true;
}

void controls_set_binding(int page_idx, ctrl_button_id_t btn, ctrl_action_id_t action) {
    if (page_idx >= 0 && page_idx < CTRL_MAX_PAGES &&
        btn >= 0 && btn < CTRL_BTN_COUNT &&
        action >= 0 && action < ACTION_COUNT) {
        g_controls.page_map[page_idx][btn] = action;
    }
}

ctrl_action_id_t controls_get_binding(int page_idx, ctrl_button_id_t btn) {
    if (page_idx >= 0 && page_idx < CTRL_MAX_PAGES &&
        btn >= 0 && btn < CTRL_BTN_COUNT) {
        return g_controls.page_map[page_idx][btn];
    }
    return ACTION_NONE;
}

void controls_cycle_binding(int page_idx, ctrl_button_id_t btn, int delta) {
    if (page_idx < 0 || page_idx >= CTRL_MAX_PAGES ||
        btn < 0 || btn >= CTRL_BTN_COUNT) return;

    int cur = (int)g_controls.page_map[page_idx][btn];
    int next = (cur + delta + ACTION_COUNT) % ACTION_COUNT;
    g_controls.page_map[page_idx][btn] = (ctrl_action_id_t)next;
}

void controls_execute_action(ctrl_action_id_t action) {
    if (action == ACTION_NONE || action >= ACTION_COUNT) return;

    layout_config_t* cfg = layout_get_current();

    switch (action) {
        case ACTION_MUSIC_PLAY_PAUSE:
            audio_toggle_play_pause();
            break;
        case ACTION_MUSIC_NEXT_TRACK:
            audio_next_track();
            break;
        case ACTION_MUSIC_PREV_TRACK:
            audio_prev_track();
            break;
        case ACTION_MUSIC_VOL_UP:
            audio_adjust_volume(+0.05f);
            break;
        case ACTION_MUSIC_VOL_DOWN:
            audio_adjust_volume(-0.05f);
            break;
        case ACTION_AUDIO_TOGGLE_DUCKING:
            audio_toggle_ducking_enabled();
            layout_save_to_sd();
            break;
        case ACTION_SYNTH_TOGGLE_MASTER:
            synth_toggle_master();
            layout_save_to_sd();
            break;
        case ACTION_SYNTH_CYCLE_TONE:
            synth_cycle_tone_mode();
            layout_save_to_sd();
            break;
        case ACTION_NAV_CYCLE_VERBOSITY:
            nav_cycle_verbosity();
            if (nav_get_verbosity() != NAV_VERBOSITY_MUTED) {
                s_last_unmuted_verbosity = nav_get_verbosity();
            }
            layout_save_to_sd();
            break;
        case ACTION_NAV_TOGGLE_MUTE:
            if (nav_get_verbosity() == NAV_VERBOSITY_MUTED) {
                nav_set_verbosity(s_last_unmuted_verbosity);
            } else {
                s_last_unmuted_verbosity = nav_get_verbosity();
                nav_set_verbosity(NAV_VERBOSITY_MUTED);
            }
            layout_save_to_sd();
            break;
        case ACTION_NAV_TOGGLE_TURN_SPEED:
            nav_toggle_turn_speed_advisory();
            layout_save_to_sd();
            break;
        case ACTION_NAV_TOGGLE_CORNER_ADV:
            nav_toggle_corner_advisory();
            layout_save_to_sd();
            break;
        case ACTION_NAV_TOGGLE_ROUTE:
            if (g_nav.is_navigating) nav_cancel_route();
            else nav_start_route_to(30.2672f, -97.7431f, "Home");
            break;
        case ACTION_ALERT_DISMISS:
            nav_dismiss_active_callout();
            env_dismiss_alerts();
            battery_monitor_dismiss_alert();
            audio_duck_release();
            break;
        case ACTION_LAYOUT_NEXT:
            layout_cycle_style_dir(+1);
            layout_save_to_sd();
            break;
        case ACTION_LAYOUT_PREV:
            layout_cycle_style_dir(-1);
            layout_save_to_sd();
            break;
        case ACTION_SPLIT_LEFT_CYCLE:
            layout_cycle_split_left();
            layout_save_to_sd();
            break;
        case ACTION_SPLIT_RIGHT_CYCLE:
            layout_cycle_split_right();
            layout_save_to_sd();
            break;
        case ACTION_THEME_NEXT:
            theme_cycle_next();
            layout_save_to_sd();
            break;
        case ACTION_TOGGLE_GRAVEL_GUI:
            layout_toggle_gravel_gui();
            layout_save_to_sd();
            break;
        case ACTION_TOGGLE_3D_DEPTH:
            layout_toggle_stereo_3d_depth();
            layout_save_to_sd();
            break;
        case ACTION_TAB_NEXT:
            ui_cycle_tab(+1);
            break;
        case ACTION_TAB_PREV:
            ui_cycle_tab(-1);
            break;
        case ACTION_TOGGLE_BLACK_ICE:
            env_toggle_black_ice();
            layout_save_to_sd();
            break;
        case ACTION_TOGGLE_GRADE_ADVISOR:
            env_toggle_grade_advisor();
            layout_save_to_sd();
            break;
        case ACTION_TOGGLE_CAMERAS:
            safety_camera_toggle();
            layout_save_to_sd();
            break;
        case ACTION_TOGGLE_UNITS:
            if (cfg) {
                cfg->units = (cfg->units == UNITS_IMPERIAL) ? UNITS_METRIC : UNITS_IMPERIAL;
                layout_save_to_sd();
            }
            break;
        case ACTION_TOGGLE_3D_MAP:
            nav_toggle_perspective_3d_map();
            layout_save_to_sd();
            break;
        case ACTION_TOGGLE_AUTO_ZOOM:
            nav_toggle_speed_auto_zoom();
            layout_save_to_sd();
            break;
        case ACTION_TOGGLE_AUTO_DAY_NIGHT:
            day_night_toggle_enabled();
            if (!day_night_is_enabled() && cfg) {
                theme_set(cfg->theme);
            }
            layout_save_to_sd();
            break;
        case ACTION_TOGGLE_DEAD_RECKONING:
            dead_reckoning_toggle();
            layout_save_to_sd();
            break;
        case ACTION_TOGGLE_CONFIG_SYNC:
            config_sync_toggle();
            layout_save_to_sd();
            break;
        case ACTION_TOGGLE_POWER_SAVER:
            power_saver_toggle();
            break;
        case ACTION_CYCLE_FPS_LIMIT:
            power_cycle_fps_limit();
            break;
        case ACTION_TOGGLE_TRIP_LOGGER:
            trip_logger_toggle();
            break;
        case ACTION_TOGGLE_STEALTH_MODE:
            day_night_toggle_stealth();
            layout_request_save_debounced();
            break;
        case ACTION_CYCLE_DRIVE_PROFILE:
            drive_profiles_cycle_next();
            break;
        case ACTION_TOGGLE_TOUCH_LOCK:
            controls_toggle_touch_lock();
            layout_request_save_debounced();
            break;
        case ACTION_TOGGLE_LED_MASTER:
            led_alerts_toggle_master();
            layout_request_save_debounced();
            break;
        case ACTION_TOGGLE_REVERSE_HUD:
            reverse_hud_toggle();
            layout_request_save_debounced();
            break;
        case ACTION_BT_ANSWER_HANGUP:
            if (bt_bridge_is_ringing()) bt_bridge_answer_call();
            else bt_bridge_decline_or_hangup();
            break;
        case ACTION_BT_DECLINE:
            bt_bridge_decline_or_hangup();
            break;
        case ACTION_BT_MUTE_MIC:
            bt_bridge_toggle_mute();
            break;
        case ACTION_BT_CYCLE_MIC_MODE:
            bt_bridge_cycle_mic_mode();
            layout_request_save_debounced();
            break;
        default:
            break;
    }

    synth_trigger_tactile_click();
    snprintf(g_controls.last_action_toast, sizeof(g_controls.last_action_toast),
             "CMD: %s", controls_get_action_name(action));
    g_controls.toast_timestamp_ms = osGetTime();
}

void controls_set_touch_lock(bool locked) {
    g_controls.touch_lock_enabled = locked;
    g_controls.select_hold_start_ms = 0;
}

void controls_toggle_touch_lock(void) {
    controls_set_touch_lock(!g_controls.touch_lock_enabled);
}

bool controls_is_touch_locked(void) {
    return g_controls.touch_lock_enabled;
}

void controls_update_touch_lock_hold(u32 kHeld) {
    if (!g_controls.touch_lock_enabled) {
        g_controls.select_hold_start_ms = 0;
        return;
    }
    // Hold SELECT alone for 1 second to unlock touchscreen safely
    if ((kHeld & KEY_SELECT) && !(kHeld & KEY_START)) {
        u64 now = osGetTime();
        if (g_controls.select_hold_start_ms == 0) {
            g_controls.select_hold_start_ms = now;
        } else if ((now - g_controls.select_hold_start_ms) >= 1000) {
            g_controls.touch_lock_enabled = false;
            g_controls.select_hold_start_ms = 0;
            synth_trigger_tactile_click();
            snprintf(g_controls.last_action_toast, sizeof(g_controls.last_action_toast),
                     "TOUCH UNLOCKED");
            g_controls.toast_timestamp_ms = (uint32_t)now;
            layout_request_save_debounced();
        }
    } else {
        g_controls.select_hold_start_ms = 0;
    }
}

void controls_handle_keys(int active_page, u32 kDown, u32 kHeld) {
    if (kDown == 0) return;

    // Protect START + SELECT exit chord
    if ((kHeld & KEY_START) && (kHeld & KEY_SELECT)) {
        return;
    }

    // Button capture mode for Control Editor
    if (g_controls.capture_button_mode) {
        for (int b = 0; b < CTRL_BTN_COUNT; b++) {
            if (kDown & s_hw_key_masks[b]) {
                g_controls.editor_selected_btn = b;
                g_controls.capture_button_mode = false;
                snprintf(g_controls.last_action_toast, sizeof(g_controls.last_action_toast),
                         "CAPTURED: %s", controls_get_button_name((ctrl_button_id_t)b));
                g_controls.toast_timestamp_ms = osGetTime();
                return;
            }
        }
        return;
    }

    if (active_page < 0 || active_page >= CTRL_MAX_PAGES) return;

    for (int b = 0; b < CTRL_BTN_COUNT; b++) {
        if (kDown & s_hw_key_masks[b]) {
            ctrl_action_id_t act = g_controls.page_map[active_page][b];
            if (act != ACTION_NONE) {
                controls_execute_action(act);
            }
        }
    }
}
