#ifndef THEME_H
#define THEME_H

#include <3ds.h>
#include <citro2d.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    THEME_VW_INDIGO = 0,    // Classic Volkswagen Mk5/Mk6 Indigo Blue Glow + Red Needles
    THEME_GAMEBOY_RETRO = 1,// Nintendo Game Boy DMG 4-shade Pea-Soup Green / Pixel Art
    THEME_CYBER_RACING = 2, // Modern Digital Dash, Carbon/OLED Dark, Cyan/Redline Shift Bar
    THEME_COUNT
} dashboard_theme_id_t;

typedef struct {
    dashboard_theme_id_t id;
    const char* name;
    
    // Color Palette (RGBA8)
    u32 bg_color;           // Screen background
    u32 cluster_bezel;      // Gauge outer housing / bezel
    u32 dial_face;          // Gauge face plate
    u32 dial_tick_major;    // Major tick marks
    u32 dial_tick_minor;    // Minor tick marks
    u32 dial_numbers;       // Scale text numbers
    u32 dial_glow;          // Gauge backlit ambient glow (VW Indigo)
    u32 needle_color;       // Gauge needle
    u32 needle_glow;        // Glow around needle
    u32 needle_center_cap;  // Center pin cap
    u32 text_primary;       // Main readings / digital readout
    u32 text_secondary;     // Units label / subtitles
    u32 warn_color;         // Warning thresholds (e.g. high coolant)
    u32 redline_color;      // Redline / RPM limit
    u32 mfa_screen_bg;      // Central multi-function display box
    u32 mfa_screen_text;    // Text in MFA display

    // Shift Light Bar Colors (10 LEDs)
    u32 shift_led_off;
    u32 shift_led_green;
    u32 shift_led_yellow;
    u32 shift_led_red;
    u32 shift_led_flash;

    // Visual attributes
    bool  use_pixel_font;
    float needle_thickness;
    bool  draw_3d_depth;    // Enables stereoscopic depth layers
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
