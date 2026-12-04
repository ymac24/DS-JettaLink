#include "theme.h"
#include <string.h>

static dashboard_theme_id_t s_current_theme = THEME_VW_INDIGO;

// Theme Palettes (RGBA8 format in C2D: C2D_Color32(R, G, B, A))
static const theme_palette_t s_palettes[THEME_COUNT] = {
    // 0: Classic VW Mk6 Indigo
    // Distinctive Volkswagen indigo blue backlit dials, glowing red pointers, white MFA LCD center
    {
        .id = THEME_VW_INDIGO,
        .name = "VW Mk6 Indigo",
        .bg_color          = C2D_Color32(10, 12, 18, 255),    // Deep dash cockpit dark
        .cluster_bezel     = C2D_Color32(40, 44, 52, 255),    // Brushed aluminum bezel
        .dial_face         = C2D_Color32(14, 18, 30, 255),    // Dark gauge face
        .dial_tick_major   = C2D_Color32(230, 235, 255, 255), // Clean bright white ticks
        .dial_tick_minor   = C2D_Color32(120, 140, 180, 220), // Subtle blue-white ticks
        .dial_numbers      = C2D_Color32(245, 245, 255, 255), // Crisp white numbers
        .dial_glow         = C2D_Color32(20, 45, 160, 140),   // Classic VW Indigo Blue backlighting
        .needle_color      = C2D_Color32(255, 25, 35, 255),   // Vivid glowing red needle
        .needle_glow       = C2D_Color32(255, 0, 30, 100),    // Red needle neon halo
        .needle_center_cap = C2D_Color32(28, 32, 40, 255),    // Black gauge hub
        .text_primary      = C2D_Color32(255, 255, 255, 255), // Pure white
        .text_secondary    = C2D_Color32(140, 160, 210, 255), // Cool blue secondary
        .warn_color        = C2D_Color32(255, 140, 0, 255),   // Amber warning
        .redline_color     = C2D_Color32(255, 30, 30, 255),   // Redline zone
        .mfa_screen_bg     = C2D_Color32(12, 16, 26, 255),    // Center MFA LCD screen
        .mfa_screen_text   = C2D_Color32(255, 255, 255, 255), // White dot-matrix text
        .shift_led_off     = C2D_Color32(30, 35, 45, 255),
        .shift_led_green   = C2D_Color32(0, 230, 80, 255),
        .shift_led_yellow  = C2D_Color32(255, 200, 0, 255),
        .shift_led_red     = C2D_Color32(255, 30, 30, 255),
        .shift_led_flash   = C2D_Color32(255, 255, 255, 255),
        .use_pixel_font    = false,
        .needle_thickness  = 3.2f,
        .draw_3d_depth     = true
    },

    // 1: Retro Nintendo Game Boy (DMG 4-Shade Pea-Soup Green)
    // 8-bit retro nostalgia, pixelated styling
    {
        .id = THEME_GAMEBOY_RETRO,
        .name = "Game Boy DMG",
        .bg_color          = C2D_Color32(155, 188, 15, 255),  // Lightest DMG Olive (#9BBC0F)
        .cluster_bezel     = C2D_Color32(15, 56, 15, 255),    // Darkest Olive (#0F380F)
        .dial_face         = C2D_Color32(139, 172, 15, 255),  // Light Olive (#8BAC0F)
        .dial_tick_major   = C2D_Color32(15, 56, 15, 255),    // Darkest Olive
        .dial_tick_minor   = C2D_Color32(48, 98, 48, 255),    // Dark Olive (#306230)
        .dial_numbers      = C2D_Color32(15, 56, 15, 255),
        .dial_glow         = C2D_Color32(139, 172, 15, 80),
        .needle_color      = C2D_Color32(15, 56, 15, 255),    // Solid dark pixel pointer
        .needle_glow       = C2D_Color32(48, 98, 48, 0),
        .needle_center_cap = C2D_Color32(48, 98, 48, 255),
        .text_primary      = C2D_Color32(15, 56, 15, 255),
        .text_secondary    = C2D_Color32(48, 98, 48, 255),
        .warn_color        = C2D_Color32(15, 56, 15, 255),
        .redline_color     = C2D_Color32(15, 56, 15, 255),
        .mfa_screen_bg     = C2D_Color32(155, 188, 15, 255),
        .mfa_screen_text   = C2D_Color32(15, 56, 15, 255),
        .shift_led_off     = C2D_Color32(139, 172, 15, 255),
        .shift_led_green   = C2D_Color32(48, 98, 48, 255),
        .shift_led_yellow  = C2D_Color32(15, 56, 15, 255),
        .shift_led_red     = C2D_Color32(15, 56, 15, 255),
        .shift_led_flash   = C2D_Color32(15, 56, 15, 255),
        .use_pixel_font    = true,
        .needle_thickness  = 4.0f,
        .draw_3d_depth     = true
    },

    // 2: Cyber / Digital Racing
    // OLED pure black, high-contrast neon cyan, amber telemetry, high-intensity rev bar
    {
        .id = THEME_CYBER_RACING,
        .name = "Cyber Racing",
        .bg_color          = C2D_Color32(4, 4, 6, 255),       // Pitch OLED black
        .cluster_bezel     = C2D_Color32(20, 24, 30, 255),    // Dark carbon frame
        .dial_face         = C2D_Color32(8, 12, 16, 255),     // Dark gunmetal
        .dial_tick_major   = C2D_Color32(0, 229, 255, 255),   // Electric Cyan
        .dial_tick_minor   = C2D_Color32(0, 120, 140, 180),   // Dim cyan
        .dial_numbers      = C2D_Color32(220, 240, 255, 255),
        .dial_glow         = C2D_Color32(0, 180, 220, 60),    // Cyan laser glow
        .needle_color      = C2D_Color32(0, 229, 255, 255),   // Cyan laser needle
        .needle_glow       = C2D_Color32(0, 229, 255, 140),
        .needle_center_cap = C2D_Color32(12, 16, 22, 255),
        .text_primary      = C2D_Color32(0, 240, 255, 255),   // Electric Cyan
        .text_secondary    = C2D_Color32(255, 180, 0, 255),   // Warning Amber
        .warn_color        = C2D_Color32(255, 179, 0, 255),
        .redline_color     = C2D_Color32(255, 23, 68, 255),   // Neon Crimson
        .mfa_screen_bg     = C2D_Color32(10, 14, 20, 255),
        .mfa_screen_text   = C2D_Color32(0, 240, 255, 255),
        .shift_led_off     = C2D_Color32(20, 25, 35, 255),
        .shift_led_green   = C2D_Color32(0, 230, 118, 255),
        .shift_led_yellow  = C2D_Color32(255, 214, 0, 255),
        .shift_led_red     = C2D_Color32(255, 23, 68, 255),
        .shift_led_flash   = C2D_Color32(255, 255, 255, 255),
        .use_pixel_font    = false,
        .needle_thickness  = 2.8f,
        .draw_3d_depth     = true
    }
};

void theme_init(void) {
    s_current_theme = THEME_VW_INDIGO;
}

void theme_set(dashboard_theme_id_t theme_id) {
    if (theme_id >= 0 && theme_id < THEME_COUNT) {
        s_current_theme = theme_id;
    }
}

dashboard_theme_id_t theme_get_current(void) {
    return s_current_theme;
}

const theme_palette_t* theme_get_palette(void) {
    return &s_palettes[s_current_theme];
}

void theme_cycle_next(void) {
    s_current_theme = (dashboard_theme_id_t)((s_current_theme + 1) % THEME_COUNT);
}

const char* theme_get_name(dashboard_theme_id_t theme_id) {
    if (theme_id >= 0 && theme_id < THEME_COUNT) {
        return s_palettes[theme_id].name;
    }
    return "Unknown";
}
