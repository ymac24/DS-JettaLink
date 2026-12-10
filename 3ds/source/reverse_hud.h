#ifndef REVERSE_HUD_H
#define REVERSE_HUD_H

#include <3ds.h>
#include <citro2d.h>
#include <stdbool.h>
#include <stdint.h>
#include "theme.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool    enabled;          // DEFAULT: TRUE (user choice persisted in layout.cfg)
    bool    active;           // True while vehicle is in GEAR_REVERSE and enabled
    float   steering_deg;     // Live G85 steering angle (-540 to +540)
    float   speed_mph;
    uint8_t doors_mask;       // Door/Trunk ajar flags
} reverse_hud_state_t;

extern reverse_hud_state_t g_reverse_hud;

void reverse_hud_init(void);
void reverse_hud_cleanup(void);
void reverse_hud_update(int current_gear, float steering_deg, float speed_mph, uint8_t doors_mask);

void reverse_hud_set_enabled(bool enabled);
void reverse_hud_toggle(void);
bool reverse_hud_is_enabled(void);
bool reverse_hud_is_active(void);

void reverse_hud_render_top(const theme_palette_t* pal);

#ifdef __cplusplus
}
#endif

#endif // REVERSE_HUD_H
