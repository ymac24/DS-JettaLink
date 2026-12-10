#include "theme.h"
#include <string.h>

#define THEME_RGBA(r, g, b, a) ((u32)((((u32)(a) & 0xFFU) << 24) | (((u32)(b) & 0xFFU) << 16) | (((u32)(g) & 0xFFU) << 8) | ((u32)(r) & 0xFFU)))

static dashboard_theme_id_t s_current_theme = THEME_VW_INDIGO;

static const theme_palette_t s_palettes[THEME_COUNT] = {
    // 0: THEME_VW_INDIGO
    {
        .id = THEME_VW_INDIGO,
        .name = "VW OEM Indigo Blue",
        .bg_color = THEME_RGBA(10, 12, 20, 255),
        .cluster_bezel = THEME_RGBA(35, 40, 50, 255),
        .dial_face = THEME_RGBA(18, 22, 35, 255),
        .dial_tick_major = THEME_RGBA(120, 180, 255, 255),
        .dial_tick_minor = THEME_RGBA(60, 100, 180, 255),
        .dial_numbers = THEME_RGBA(180, 215, 255, 255),
        .dial_glow = THEME_RGBA(30, 80, 200, 140),
        .needle_color = THEME_RGBA(245, 30, 30, 255),
        .needle_glow = THEME_RGBA(255, 50, 50, 180),
        .needle_center_cap = THEME_RGBA(30, 30, 35, 255),
        .text_primary = THEME_RGBA(235, 245, 255, 255),
        .text_secondary = THEME_RGBA(120, 160, 210, 255),
        .warn_color = THEME_RGBA(255, 180, 0, 255),
        .redline_color = THEME_RGBA(230, 40, 40, 255),
        .mfa_screen_bg = THEME_RGBA(8, 12, 24, 255),
        .mfa_screen_text = THEME_RGBA(100, 175, 255, 255),
        .shift_led_off = THEME_RGBA(25, 30, 40, 255),
        .shift_led_green = THEME_RGBA(50, 220, 90, 255),
        .shift_led_yellow = THEME_RGBA(245, 210, 40, 255),
        .shift_led_red = THEME_RGBA(250, 40, 40, 255),
        .shift_led_flash = THEME_RGBA(140, 200, 255, 255),
        .use_pixel_font = false,
        .needle_thickness = 3.0f,
        .draw_3d_depth = true
    },
    // 1: THEME_GAMEBOY_RETRO
    {
        .id = THEME_GAMEBOY_RETRO,
        .name = "Game Boy DMG Retro",
        .bg_color = THEME_RGBA(155, 188, 15, 255),
        .cluster_bezel = THEME_RGBA(15, 56, 15, 255),
        .dial_face = THEME_RGBA(139, 172, 15, 255),
        .dial_tick_major = THEME_RGBA(15, 56, 15, 255),
        .dial_tick_minor = THEME_RGBA(48, 98, 48, 255),
        .dial_numbers = THEME_RGBA(15, 56, 15, 255),
        .dial_glow = THEME_RGBA(139, 172, 15, 80),
        .needle_color = THEME_RGBA(15, 56, 15, 255),
        .needle_glow = THEME_RGBA(48, 98, 48, 100),
        .needle_center_cap = THEME_RGBA(15, 56, 15, 255),
        .text_primary = THEME_RGBA(15, 56, 15, 255),
        .text_secondary = THEME_RGBA(48, 98, 48, 255),
        .warn_color = THEME_RGBA(48, 98, 48, 255),
        .redline_color = THEME_RGBA(15, 56, 15, 255),
        .mfa_screen_bg = THEME_RGBA(139, 172, 15, 255),
        .mfa_screen_text = THEME_RGBA(15, 56, 15, 255),
        .shift_led_off = THEME_RGBA(139, 172, 15, 255),
        .shift_led_green = THEME_RGBA(48, 98, 48, 255),
        .shift_led_yellow = THEME_RGBA(48, 98, 48, 255),
        .shift_led_red = THEME_RGBA(15, 56, 15, 255),
        .shift_led_flash = THEME_RGBA(15, 56, 15, 255),
        .use_pixel_font = true,
        .needle_thickness = 4.0f,
        .draw_3d_depth = false
    },
    // 2: THEME_CYBER_RACING
    {
        .id = THEME_CYBER_RACING,
        .name = "Cyberpunk Neon 2077",
        .bg_color = THEME_RGBA(12, 10, 18, 255),
        .cluster_bezel = THEME_RGBA(30, 24, 45, 255),
        .dial_face = THEME_RGBA(20, 15, 30, 255),
        .dial_tick_major = THEME_RGBA(0, 240, 255, 255),
        .dial_tick_minor = THEME_RGBA(0, 130, 160, 255),
        .dial_numbers = THEME_RGBA(255, 230, 0, 255),
        .dial_glow = THEME_RGBA(0, 240, 255, 120),
        .needle_color = THEME_RGBA(255, 0, 90, 255),
        .needle_glow = THEME_RGBA(255, 0, 120, 200),
        .needle_center_cap = THEME_RGBA(15, 10, 20, 255),
        .text_primary = THEME_RGBA(0, 255, 220, 255),
        .text_secondary = THEME_RGBA(240, 200, 0, 255),
        .warn_color = THEME_RGBA(255, 160, 0, 255),
        .redline_color = THEME_RGBA(255, 0, 70, 255),
        .mfa_screen_bg = THEME_RGBA(16, 12, 26, 255),
        .mfa_screen_text = THEME_RGBA(0, 240, 255, 255),
        .shift_led_off = THEME_RGBA(25, 20, 35, 255),
        .shift_led_green = THEME_RGBA(0, 255, 140, 255),
        .shift_led_yellow = THEME_RGBA(255, 230, 0, 255),
        .shift_led_red = THEME_RGBA(255, 0, 80, 255),
        .shift_led_flash = THEME_RGBA(255, 255, 255, 255),
        .use_pixel_font = false,
        .needle_thickness = 3.5f,
        .draw_3d_depth = true
    },
    // 3: THEME_GRAN_TURISMO
    {
        .id = THEME_GRAN_TURISMO,
        .name = "Gran Turismo Track HUD",
        .bg_color = THEME_RGBA(14, 15, 18, 255),
        .cluster_bezel = THEME_RGBA(40, 42, 48, 255),
        .dial_face = THEME_RGBA(22, 24, 28, 255),
        .dial_tick_major = THEME_RGBA(240, 245, 250, 255),
        .dial_tick_minor = THEME_RGBA(110, 115, 125, 255),
        .dial_numbers = THEME_RGBA(255, 255, 255, 255),
        .dial_glow = THEME_RGBA(255, 255, 255, 70),
        .needle_color = THEME_RGBA(255, 60, 40, 255),
        .needle_glow = THEME_RGBA(255, 80, 60, 180),
        .needle_center_cap = THEME_RGBA(28, 30, 34, 255),
        .text_primary = THEME_RGBA(250, 250, 250, 255),
        .text_secondary = THEME_RGBA(160, 165, 175, 255),
        .warn_color = THEME_RGBA(255, 190, 30, 255),
        .redline_color = THEME_RGBA(245, 45, 45, 255),
        .mfa_screen_bg = THEME_RGBA(10, 11, 14, 255),
        .mfa_screen_text = THEME_RGBA(240, 240, 245, 255),
        .shift_led_off = THEME_RGBA(30, 32, 38, 255),
        .shift_led_green = THEME_RGBA(0, 180, 255, 255),
        .shift_led_yellow = THEME_RGBA(255, 210, 20, 255),
        .shift_led_red = THEME_RGBA(255, 30, 30, 255),
        .shift_led_flash = THEME_RGBA(255, 70, 70, 255),
        .use_pixel_font = false,
        .needle_thickness = 3.2f,
        .draw_3d_depth = true
    },
    // 4: THEME_AUDI_SPORT_RALLY
    {
        .id = THEME_AUDI_SPORT_RALLY,
        .name = "Audi Sport Quattro Rally",
        .bg_color = THEME_RGBA(8, 8, 10, 255),
        .cluster_bezel = THEME_RGBA(28, 28, 32, 255),
        .dial_face = THEME_RGBA(16, 16, 18, 255),
        .dial_tick_major = THEME_RGBA(255, 90, 40, 255),
        .dial_tick_minor = THEME_RGBA(180, 60, 30, 255),
        .dial_numbers = THEME_RGBA(255, 240, 230, 255),
        .dial_glow = THEME_RGBA(255, 60, 20, 90),
        .needle_color = THEME_RGBA(255, 40, 20, 255),
        .needle_glow = THEME_RGBA(255, 50, 30, 190),
        .needle_center_cap = THEME_RGBA(24, 24, 26, 255),
        .text_primary = THEME_RGBA(255, 245, 240, 255),
        .text_secondary = THEME_RGBA(240, 140, 80, 255),
        .warn_color = THEME_RGBA(255, 170, 20, 255),
        .redline_color = THEME_RGBA(255, 30, 20, 255),
        .mfa_screen_bg = THEME_RGBA(12, 10, 10, 255),
        .mfa_screen_text = THEME_RGBA(255, 120, 50, 255),
        .shift_led_off = THEME_RGBA(26, 24, 24, 255),
        .shift_led_green = THEME_RGBA(255, 170, 0, 255),
        .shift_led_yellow = THEME_RGBA(255, 100, 20, 255),
        .shift_led_red = THEME_RGBA(255, 25, 20, 255),
        .shift_led_flash = THEME_RGBA(255, 255, 255, 255),
        .use_pixel_font = false,
        .needle_thickness = 3.6f,
        .draw_3d_depth = true
    },
    // 5: THEME_PORSCHE_MARTINI (White/Silver dial, Navy bezels, Cyan & Crimson stripes)
    {
        .id = THEME_PORSCHE_MARTINI,
        .name = "Porsche Martini Racing",
        .bg_color = THEME_RGBA(16, 24, 40, 255),       // Deep Navy
        .cluster_bezel = THEME_RGBA(30, 48, 80, 255),   // Navy Rim
        .dial_face = THEME_RGBA(235, 238, 242, 255),    // Silver-White Dial Face
        .dial_tick_major = THEME_RGBA(16, 24, 40, 255), // Navy Ticks
        .dial_tick_minor = THEME_RGBA(70, 95, 130, 255),// Slate Minor Ticks
        .dial_numbers = THEME_RGBA(16, 24, 40, 255),    // Crisp Navy Numbers
        .dial_glow = THEME_RGBA(0, 180, 240, 60),       // Martini Cyan Glow
        .needle_color = THEME_RGBA(220, 20, 40, 255),   // Martini Crimson Needle
        .needle_glow = THEME_RGBA(240, 40, 60, 160),
        .needle_center_cap = THEME_RGBA(20, 30, 50, 255),
        .text_primary = THEME_RGBA(245, 248, 255, 255),
        .text_secondary = THEME_RGBA(110, 190, 240, 255),// Cyan Secondary
        .warn_color = THEME_RGBA(250, 160, 20, 255),
        .redline_color = THEME_RGBA(220, 20, 40, 255),
        .mfa_screen_bg = THEME_RGBA(12, 18, 32, 255),
        .mfa_screen_text = THEME_RGBA(0, 210, 255, 255),
        .shift_led_off = THEME_RGBA(24, 34, 55, 255),
        .shift_led_green = THEME_RGBA(0, 200, 240, 255), // Martini Cyan
        .shift_led_yellow = THEME_RGBA(40, 100, 220, 255),// Royal Blue
        .shift_led_red = THEME_RGBA(220, 20, 40, 255),   // Crimson Red
        .shift_led_flash = THEME_RGBA(255, 255, 255, 255),
        .use_pixel_font = false,
        .needle_thickness = 3.2f,
        .draw_3d_depth = true
    },
    // 6: THEME_INITIAL_D_TOFU (AE86 Midnight Touge Amber Digital Cluster)
    {
        .id = THEME_INITIAL_D_TOFU,
        .name = "Initial D Touge Digital",
        .bg_color = THEME_RGBA(6, 6, 8, 255),          // Deep Night Pitch
        .cluster_bezel = THEME_RGBA(24, 22, 20, 255),
        .dial_face = THEME_RGBA(14, 12, 10, 255),
        .dial_tick_major = THEME_RGBA(255, 160, 20, 255),// Fluorescent Amber
        .dial_tick_minor = THEME_RGBA(160, 95, 15, 255),
        .dial_numbers = THEME_RGBA(255, 175, 30, 255),
        .dial_glow = THEME_RGBA(255, 140, 0, 100),
        .needle_color = THEME_RGBA(255, 200, 50, 255),   // Amber Bar Needle
        .needle_glow = THEME_RGBA(255, 160, 20, 190),
        .needle_center_cap = THEME_RGBA(30, 25, 20, 255),
        .text_primary = THEME_RGBA(255, 190, 40, 255),
        .text_secondary = THEME_RGBA(190, 130, 30, 255),
        .warn_color = THEME_RGBA(255, 100, 10, 255),
        .redline_color = THEME_RGBA(255, 45, 20, 255),
        .mfa_screen_bg = THEME_RGBA(10, 8, 6, 255),
        .mfa_screen_text = THEME_RGBA(255, 175, 30, 255),
        .shift_led_off = THEME_RGBA(28, 22, 18, 255),
        .shift_led_green = THEME_RGBA(255, 190, 40, 255),
        .shift_led_yellow = THEME_RGBA(255, 130, 20, 255),
        .shift_led_red = THEME_RGBA(255, 40, 20, 255),
        .shift_led_flash = THEME_RGBA(255, 240, 200, 255),
        .use_pixel_font = true,
        .needle_thickness = 4.2f,
        .draw_3d_depth = false
    },
    // 7: THEME_FORMULA_ONE (Matte Carbon, High-Vis Fluorescent Yellow & Purple Delta)
    {
        .id = THEME_FORMULA_ONE,
        .name = "Formula 1 Steering HUD",
        .bg_color = THEME_RGBA(12, 12, 14, 255),
        .cluster_bezel = THEME_RGBA(36, 36, 42, 255),
        .dial_face = THEME_RGBA(18, 18, 22, 255),
        .dial_tick_major = THEME_RGBA(220, 255, 0, 255),  // High-Vis Fluorescent Yellow
        .dial_tick_minor = THEME_RGBA(110, 130, 20, 255),
        .dial_numbers = THEME_RGBA(245, 255, 220, 255),
        .dial_glow = THEME_RGBA(200, 240, 0, 80),
        .needle_color = THEME_RGBA(220, 255, 0, 255),
        .needle_glow = THEME_RGBA(220, 255, 0, 180),
        .needle_center_cap = THEME_RGBA(25, 25, 30, 255),
        .text_primary = THEME_RGBA(255, 255, 255, 255),
        .text_secondary = THEME_RGBA(180, 100, 255, 255),// Purple Delta Accents
        .warn_color = THEME_RGBA(255, 170, 0, 255),
        .redline_color = THEME_RGBA(255, 20, 40, 255),
        .mfa_screen_bg = THEME_RGBA(10, 10, 12, 255),
        .mfa_screen_text = THEME_RGBA(0, 245, 255, 255), // Cyan Pit Display
        .shift_led_off = THEME_RGBA(28, 28, 35, 255),
        .shift_led_green = THEME_RGBA(0, 255, 100, 255),  // Green Sector 1
        .shift_led_yellow = THEME_RGBA(255, 40, 40, 255), // Red Shift
        .shift_led_red = THEME_RGBA(180, 60, 255, 255),  // Purple Shift Flash
        .shift_led_flash = THEME_RGBA(0, 240, 255, 255),
        .use_pixel_font = false,
        .needle_thickness = 3.4f,
        .draw_3d_depth = true
    },
    // 8: THEME_STEALTH_OLED_RED (Audi RS Night Vision Monochromatic Red)
    {
        .id = THEME_STEALTH_OLED_RED,
        .name = "Audi RS Night Vision Red",
        .bg_color = THEME_RGBA(0, 0, 0, 255),            // Pure Pitch Black
        .cluster_bezel = THEME_RGBA(35, 10, 12, 255),
        .dial_face = THEME_RGBA(12, 4, 5, 255),
        .dial_tick_major = THEME_RGBA(240, 30, 40, 255), // Pure Night Red
        .dial_tick_minor = THEME_RGBA(130, 20, 25, 255),
        .dial_numbers = THEME_RGBA(245, 60, 65, 255),
        .dial_glow = THEME_RGBA(200, 20, 30, 90),
        .needle_color = THEME_RGBA(255, 45, 55, 255),
        .needle_glow = THEME_RGBA(255, 30, 40, 190),
        .needle_center_cap = THEME_RGBA(25, 8, 10, 255),
        .text_primary = THEME_RGBA(255, 80, 85, 255),
        .text_secondary = THEME_RGBA(180, 40, 45, 255),
        .warn_color = THEME_RGBA(255, 140, 30, 255),
        .redline_color = THEME_RGBA(255, 20, 30, 255),
        .mfa_screen_bg = THEME_RGBA(8, 2, 3, 255),
        .mfa_screen_text = THEME_RGBA(255, 60, 65, 255),
        .shift_led_off = THEME_RGBA(22, 6, 8, 255),
        .shift_led_green = THEME_RGBA(160, 25, 30, 255),
        .shift_led_yellow = THEME_RGBA(220, 35, 40, 255),
        .shift_led_red = THEME_RGBA(255, 45, 50, 255),
        .shift_led_flash = THEME_RGBA(255, 180, 180, 255),
        .use_pixel_font = false,
        .needle_thickness = 3.0f,
        .draw_3d_depth = true
    },
    // 9: THEME_GTI_CLARK_PLAID (Volkswagen GTI Heritage Anthracite, Red Stripe & White)
    {
        .id = THEME_GTI_CLARK_PLAID,
        .name = "VW GTI Heritage Plaid",
        .bg_color = THEME_RGBA(15, 16, 18, 255),       // Dark Anthracite
        .cluster_bezel = THEME_RGBA(42, 44, 48, 255),
        .dial_face = THEME_RGBA(24, 25, 28, 255),
        .dial_tick_major = THEME_RGBA(255, 255, 255, 255),// Crisp Pure White
        .dial_tick_minor = THEME_RGBA(130, 135, 145, 255),
        .dial_numbers = THEME_RGBA(245, 245, 250, 255),
        .dial_glow = THEME_RGBA(230, 25, 35, 80),        // Subtle GTI Red Rim Glow
        .needle_color = THEME_RGBA(235, 30, 40, 255),    // GTI Red Needle
        .needle_glow = THEME_RGBA(255, 50, 60, 180),
        .needle_center_cap = THEME_RGBA(32, 33, 36, 255),
        .text_primary = THEME_RGBA(250, 250, 250, 255),
        .text_secondary = THEME_RGBA(220, 40, 50, 255),  // Red Text Highlights
        .warn_color = THEME_RGBA(255, 180, 20, 255),
        .redline_color = THEME_RGBA(235, 25, 35, 255),
        .mfa_screen_bg = THEME_RGBA(12, 13, 15, 255),
        .mfa_screen_text = THEME_RGBA(240, 240, 245, 255),
        .shift_led_off = THEME_RGBA(30, 32, 35, 255),
        .shift_led_green = THEME_RGBA(240, 240, 240, 255),// White LEDs
        .shift_led_yellow = THEME_RGBA(255, 180, 20, 255),// Amber
        .shift_led_red = THEME_RGBA(235, 30, 40, 255),   // GTI Red
        .shift_led_flash = THEME_RGBA(255, 80, 90, 255),
        .use_pixel_font = false,
        .needle_thickness = 3.5f,
        .draw_3d_depth = true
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
