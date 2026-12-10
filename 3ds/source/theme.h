#ifndef THEME_H
#define THEME_H

#include <3ds.h>
#include <citro2d.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    THEME_VW_INDIGO        = 0, // Classic Volkswagen Mk5/Mk6 Indigo Blue Glow + Red Needles
    THEME_GAMEBOY_RETRO    = 1, // Nintendo Game Boy DMG 4-shade Pea-Soup Green / Pixel Art
    THEME_CYBER_RACING     = 2, // Modern Digital Dash, Carbon/OLED Dark, Cyan/Redline Shift Bar
    THEME_GRAN_TURISMO     = 3, // Gran Turismo Pro Motorsport HUD (Carbon, White/Blue/Red Shift Lights)
    THEME_AUDI_SPORT_RALLY = 4, // Audi Sport Quattro Group B Rally Cluster (Matte Black, Red & Amber)
    THEME_PORSCHE_MARTINI  = 5, // Porsche Martini Racing Livery (White/Silver Dial, Navy, Cyan & Crimson)
    THEME_INITIAL_D_TOFU   = 6, // Midnight Touge AE86 Digital Cluster (Retro Amber Monochrome LCD)
    THEME_FORMULA_ONE      = 7, // Modern F1 Steering Wheel Telemetry (Carbon, Fluor Yellow & Purple Delta)
    THEME_STEALTH_OLED_RED = 8, // Audi RS Night Vision Red (Pitch OLED Black & Monochromatic Red)
    THEME_GTI_CLARK_PLAID  = 9, // Volkswagen GTI Heritage (Anthracite Metal, Red Pinstripe & White Ticks)
    THEME_COUNT            = 10
} dashboard_theme_id_t;

typedef struct {
    dashboard_theme_id_t id;
    const char* name;
    
    // Color Palette (RGBA8)
    u32 bg_color;
    u32 cluster_bezel;
    u32 dial_face;
    u32 dial_tick_major;
    u32 dial_tick_minor;
    u32 dial_numbers;
    u32 dial_glow;
    u32 needle_color;
    u32 needle_glow;
    u32 needle_center_cap;
    u32 text_primary;
    u32 text_secondary;
    u32 warn_color;
    u32 redline_color;
    u32 mfa_screen_bg;
    u32 mfa_screen_text;

    // Shift Light Bar Colors (10 LEDs)
    u32 shift_led_off;
    u32 shift_led_green;
    u32 shift_led_yellow;
    u32 shift_led_red;
    u32 shift_led_flash;

    // Visual attributes
    bool  use_pixel_font;
    float needle_thickness;
    bool  draw_3d_depth;
} theme_palette_t;

void theme_init(void);
void theme_set(dashboard_theme_id_t theme_id);
dashboard_theme_id_t theme_get_current(void);
const theme_palette_t* theme_get_palette(void);
void theme_cycle_next(void);
const char* theme_get_name(dashboard_theme_id_t theme_id);

#ifdef __cplusplus
}
#endif

#endif // THEME_H
