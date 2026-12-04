#ifndef DAY_NIGHT_ADAPTER_H
#define DAY_NIGHT_ADAPTER_H

#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>
#include "theme.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool enabled; // Opt-in auto theme switching (Default OFF to preserve manual theme)

    dashboard_theme_id_t day_theme;   // Adjustable Day Theme (Default: THEME_VW_INDIGO)
    dashboard_theme_id_t night_theme; // Adjustable Night Theme (Default: THEME_STEALTH_OLED_RED)

    bool is_night_mode;
    bool headlights_active;
    float solar_elevation_deg;
    bool solar_is_night;

    bool     lcd_svc_ready;
    uint32_t internal_brightness_raw;
    int      internal_brightness_pct; // 0..100%
    uint8_t  glare_dim_alpha;         // 0..75 glare-reduction overlay alpha

    char active_reason[48];
} day_night_state_t;

void day_night_init(void);
void day_night_cleanup(void);
void day_night_update(bool headlights_on, float gps_lat, float gps_lon,
                      int day_of_year, float local_hour_f);

void day_night_toggle_enabled(void);
void day_night_set_enabled(bool enabled);
bool day_night_is_enabled(void);

void day_night_set_day_theme(dashboard_theme_id_t t);
void day_night_cycle_day_theme(void);
dashboard_theme_id_t day_night_get_day_theme(void);

void day_night_set_night_theme(dashboard_theme_id_t t);
void day_night_cycle_night_theme(void);
dashboard_theme_id_t day_night_get_night_theme(void);

uint8_t day_night_get_glare_dim_alpha(void);

extern day_night_state_t g_day_night;

#ifdef __cplusplus
}
#endif

#endif // DAY_NIGHT_ADAPTER_H
