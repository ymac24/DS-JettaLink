#include "led_alerts.h"
#include "telemetry.h"
#include <stdio.h>
#include <string.h>

// Standard 3DS MCU Notification RGB LED 100-byte pattern (MCU register 0x2D)
typedef struct {
    u8 delay;
    u8 smoothing;
    u8 loop_delay;
    u8 blink_speed;
    u8 r[32];
    u8 g[32];
    u8 b[32];
} mcu_rgb_pattern_t;

led_alerts_state_t g_led_alerts;

static u64 s_last_led_eval_ms = 0;

static void write_led_pattern(u8 r, u8 g, u8 b, bool blink, bool fast_flash) {
    if (!g_led_alerts.mcu_ready) return;

    mcu_rgb_pattern_t pat;
    memset(&pat, 0, sizeof(pat));
    pat.delay      = fast_flash ? 0x06 : (blink ? 0x20 : 0x40);
    pat.smoothing  = fast_flash ? 0x00 : (blink ? 0x20 : 0x10);
    pat.loop_delay = (r == 0 && g == 0 && b == 0) ? 0xFF : 0x00;

    for (int i = 0; i < 32; i++) {
        bool on = true;
        if (fast_flash) on = ((i & 3) < 2);
        else if (blink) on = (i < 16);
        pat.r[i] = on ? r : 0;
        pat.g[i] = on ? g : 0;
        pat.b[i] = on ? b : 0;
    }

    MCUHWC_WriteRegister(0x2D, (const u8*)&pat, sizeof(pat));
}

static void apply_led_state(led_visual_state_t next_state) {
    if (next_state == g_led_alerts.active_state) return;
    g_led_alerts.active_state = next_state;

    switch (next_state) {
        case LED_STATE_CRITICAL_RED:
            write_led_pattern(255, 0, 0, false, true);
            strncpy(g_led_alerts.status_str, "LED: CRIT ALERT (RED)", sizeof(g_led_alerts.status_str) - 1);
            break;
        case LED_STATE_BLACK_ICE_CYAN:
            write_led_pattern(0, 220, 255, true, false);
            strncpy(g_led_alerts.status_str, "LED: BLACK ICE (CYAN)", sizeof(g_led_alerts.status_str) - 1);
            break;
        case LED_STATE_CAMERA_BLUE:
            write_led_pattern(0, 90, 255, true, false);
            strncpy(g_led_alerts.status_str, "LED: CAMERA (BLUE)", sizeof(g_led_alerts.status_str) - 1);
            break;
        case LED_STATE_NAV_CUE_TEAL:
            write_led_pattern(0, 230, 170, false, false);
            strncpy(g_led_alerts.status_str, "LED: NAV CUE (TEAL)", sizeof(g_led_alerts.status_str) - 1);
            break;
        case LED_STATE_STATUS_GREEN:
            write_led_pattern(0, 240, 80, false, false);
            strncpy(g_led_alerts.status_str, "LED: STATUS (GREEN)", sizeof(g_led_alerts.status_str) - 1);
            break;
        case LED_STATE_LOW_BATT_AMBER:
            write_led_pattern(255, 130, 0, true, false);
            strncpy(g_led_alerts.status_str, "LED: LOW BATT (AMBER)", sizeof(g_led_alerts.status_str) - 1);
            break;
        case LED_STATE_SHIFT_GREEN:
            write_led_pattern(0, 220, 40, false, false);
            strncpy(g_led_alerts.status_str, "LED: SHIFT 1 (GRN)", sizeof(g_led_alerts.status_str) - 1);
            break;
        case LED_STATE_SHIFT_AMBER:
            write_led_pattern(255, 160, 0, false, false);
            strncpy(g_led_alerts.status_str, "LED: SHIFT 2 (AMB)", sizeof(g_led_alerts.status_str) - 1);
            break;
        case LED_STATE_SHIFT_RED_FLASH:
            write_led_pattern(255, 0, 0, false, true);
            strncpy(g_led_alerts.status_str, "LED: SHIFT REDLINE", sizeof(g_led_alerts.status_str) - 1);
            break;
        case LED_STATE_CALL_RING_CYAN_GREEN:
            write_led_pattern(0, 255, 190, false, true);
            strncpy(g_led_alerts.status_str, "LED: INCOMING CALL", sizeof(g_led_alerts.status_str) - 1);
            break;
        case LED_STATE_OFF:
        default:
            write_led_pattern(0, 0, 0, false, false);
            strncpy(g_led_alerts.status_str, g_led_alerts.master_enabled ? "LED: READY" : "LED: OFF",
                    sizeof(g_led_alerts.status_str) - 1);
            break;
    }
}

void led_alerts_init(void) {
    memset(&g_led_alerts, 0, sizeof(g_led_alerts));
    // STRICT DEFAULTS: Master OFF, Shift Light strictly OFF
    g_led_alerts.master_enabled      = false;
    g_led_alerts.alerts_enabled      = true;
    g_led_alerts.nav_cues_enabled    = true;
    g_led_alerts.status_cues_enabled = true;
    g_led_alerts.shift_light_enabled = false;
    g_led_alerts.active_state        = LED_STATE_OFF;

    Result rc = mcuHwcInit();
    g_led_alerts.mcu_ready = R_SUCCEEDED(rc);
    if (g_led_alerts.mcu_ready) {
        write_led_pattern(0, 0, 0, false, false);
    }
    strncpy(g_led_alerts.status_str, "LED: OFF", sizeof(g_led_alerts.status_str) - 1);
}

void led_alerts_cleanup(void) {
    if (g_led_alerts.mcu_ready) {
        write_led_pattern(0, 0, 0, false, false);
        mcuHwcExit();
        g_led_alerts.mcu_ready = false;
    }
    g_led_alerts.active_state = LED_STATE_OFF;
}

void led_alerts_trigger_nav_pulse(void) {
    if (!g_led_alerts.master_enabled || !g_led_alerts.nav_cues_enabled) return;
    g_led_alerts.nav_pulse_until_ms = osGetTime() + 1800;
}

void led_alerts_trigger_status_pulse(void) {
    if (!g_led_alerts.master_enabled || !g_led_alerts.status_cues_enabled) return;
    g_led_alerts.status_pulse_until_ms = osGetTime() + 1800;
}

void led_alerts_update(float rpm, int gear, bool critical_alert, bool black_ice,
                       bool camera_alert, bool low_batt) {
    if (!g_led_alerts.master_enabled) {
        if (g_led_alerts.active_state != LED_STATE_OFF) {
            apply_led_state(LED_STATE_OFF);
        }
        return;
    }

    u64 now_ms = osGetTime();
    if (now_ms - s_last_led_eval_ms < 100) return; // 10 Hz MCU evaluation
    s_last_led_eval_ms = now_ms;

    led_visual_state_t target = LED_STATE_OFF;

    // Priority 1: Incoming BT Call or Critical Safety Alerts
    if (g_led_alerts.call_ringing) {
        target = LED_STATE_CALL_RING_CYAN_GREEN;
    } else if (g_led_alerts.alerts_enabled && critical_alert) {
        target = LED_STATE_CRITICAL_RED;
    } else if (g_led_alerts.alerts_enabled && black_ice) {
        target = LED_STATE_BLACK_ICE_CYAN;
    } else if (g_led_alerts.alerts_enabled && camera_alert) {
        target = LED_STATE_CAMERA_BLUE;
    }
    // Priority 2: Navigation Cues
    else if (g_led_alerts.nav_cues_enabled && now_ms < g_led_alerts.nav_pulse_until_ms) {
        target = LED_STATE_NAV_CUE_TEAL;
    }
    // Priority 3: Status & Battery Cues
    else if (g_led_alerts.status_cues_enabled && now_ms < g_led_alerts.status_pulse_until_ms) {
        target = LED_STATE_STATUS_GREEN;
    } else if (g_led_alerts.status_cues_enabled && low_batt) {
        target = LED_STATE_LOW_BATT_AMBER;
    }
    // Priority 4: Optional Progressive 07K Shift Light (STRICT DEFAULT OFF)
    else if (g_led_alerts.shift_light_enabled && gear >= GEAR_DRIVE) {
        if (rpm >= 6200.0f)      target = LED_STATE_SHIFT_RED_FLASH;
        else if (rpm >= 5800.0f) target = LED_STATE_SHIFT_AMBER;
        else if (rpm >= 5200.0f) target = LED_STATE_SHIFT_GREEN;
    }

    apply_led_state(target);
}

void led_alerts_set_master_enabled(bool enabled) {
    g_led_alerts.master_enabled = enabled;
    if (!enabled) {
        apply_led_state(LED_STATE_OFF);
    } else {
        strncpy(g_led_alerts.status_str, "LED: READY", sizeof(g_led_alerts.status_str) - 1);
    }
}

void led_alerts_toggle_master(void) {
    led_alerts_set_master_enabled(!g_led_alerts.master_enabled);
}

bool led_alerts_is_master_enabled(void) {
    return g_led_alerts.master_enabled;
}

void led_alerts_set_alerts_enabled(bool enabled) { g_led_alerts.alerts_enabled = enabled; }
void led_alerts_toggle_alerts(void) { g_led_alerts.alerts_enabled = !g_led_alerts.alerts_enabled; }
void led_alerts_set_nav_cues_enabled(bool enabled) { g_led_alerts.nav_cues_enabled = enabled; }
void led_alerts_toggle_nav_cues(void) { g_led_alerts.nav_cues_enabled = !g_led_alerts.nav_cues_enabled; }
void led_alerts_set_status_cues_enabled(bool enabled) { g_led_alerts.status_cues_enabled = enabled; }
void led_alerts_toggle_status_cues(void) { g_led_alerts.status_cues_enabled = !g_led_alerts.status_cues_enabled; }

void led_alerts_set_shift_light_enabled(bool enabled) { g_led_alerts.shift_light_enabled = enabled; }
void led_alerts_toggle_shift_light(void) { g_led_alerts.shift_light_enabled = !g_led_alerts.shift_light_enabled; }
bool led_alerts_is_shift_light_enabled(void) { return g_led_alerts.shift_light_enabled; }
void led_alerts_set_call_ringing(bool ringing) { g_led_alerts.call_ringing = ringing; }
