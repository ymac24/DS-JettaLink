#ifndef LED_ALERTS_H
#define LED_ALERTS_H

#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LED_STATE_OFF = 0,
    LED_STATE_CRITICAL_RED,      // Overheat, Brake Fade, Cold Rev, CEL
    LED_STATE_BLACK_ICE_CYAN,    // Black Ice / Freezing Rain risk
    LED_STATE_CAMERA_BLUE,       // Speed / Red-Light Camera proximity
    LED_STATE_NAV_CUE_TEAL,      // 5s Turn Approach / Post-maneuver cue
    LED_STATE_STATUS_GREEN,      // SD Upload Complete / Spotify Connected pulse
    LED_STATE_LOW_BATT_AMBER,    // <= 1/4 3DS Battery blink
    LED_STATE_SHIFT_GREEN,       // Shift Light stage 1 (>= 5200 RPM)
    LED_STATE_SHIFT_AMBER,       // Shift Light stage 2 (>= 5800 RPM)
    LED_STATE_SHIFT_RED_FLASH,   // Shift Light stage 3 (>= 6200 RPM)
    LED_STATE_CALL_RING_CYAN_GREEN // Incoming BT Phone Call pulse
} led_visual_state_t;

typedef struct {
    bool               mcu_ready;
    bool               master_enabled;      // STRICT DEFAULT: FALSE
    bool               alerts_enabled;      // Safety / Camera / Black Ice / Overheat
    bool               nav_cues_enabled;    // Navigation turn cues
    bool               status_cues_enabled; // Upload / Spotify / Low Battery pulses
    bool               shift_light_enabled; // STRICT DEFAULT: FALSE (per user)
    bool               call_ringing;        // Live incoming phone call flag

    led_visual_state_t active_state;
    u64                status_pulse_until_ms;
    u64                nav_pulse_until_ms;
    char               status_str[48];
} led_alerts_state_t;

extern led_alerts_state_t g_led_alerts;

void led_alerts_init(void);
void led_alerts_cleanup(void);
void led_alerts_update(float rpm, int gear, bool critical_alert, bool black_ice,
                       bool camera_alert, bool low_batt);

void led_alerts_trigger_nav_pulse(void);
void led_alerts_trigger_status_pulse(void);

void led_alerts_set_master_enabled(bool enabled);
void led_alerts_toggle_master(void);
bool led_alerts_is_master_enabled(void);

void led_alerts_set_alerts_enabled(bool enabled);
void led_alerts_toggle_alerts(void);
void led_alerts_set_nav_cues_enabled(bool enabled);
void led_alerts_toggle_nav_cues(void);
void led_alerts_set_status_cues_enabled(bool enabled);
void led_alerts_toggle_status_cues(void);

void led_alerts_set_shift_light_enabled(bool enabled);
void led_alerts_toggle_shift_light(void);
bool led_alerts_is_shift_light_enabled(void);
void led_alerts_set_call_ringing(bool ringing);

#ifdef __cplusplus
}
#endif

#endif // LED_ALERTS_H
