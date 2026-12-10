#ifndef UI_H
#define UI_H

#include <3ds.h>
#include <citro2d.h>
#include "telemetry.h"
#include "theme.h"
#include "layout_manager.h"
#include "navigation.h"
#include "audio_player.h"
#include "sound_synth.h"
#include "safety_monitor.h"
#include "fuel_coach.h"
#include "mii_copilot.h"
#include "maintenance.h"
#include "speed_limit.h"
#include "powertrain_health.h"
#include "brake_thermal.h"
#include "env_grade_advisor.h"
#include "controls_manager.h"
#include "dead_reckoning.h"
#include "battery_monitor.h"
#include "day_night_adapter.h"
#include "config_sync_server.h"
#include "power_manager.h"
#include "trip_logger.h"
#include "led_alerts.h"
#include "reverse_hud.h"
#include "drive_profiles.h"
#include "dtc_scanner.h"
#include "trip_summary.h"
#include "bt_bridge.h"

#ifdef __cplusplus
extern "C" {
#endif

// Stereoscopic 3D Depth Layers (D.1)
#define STEREO_DEPTH_BG_FAR     (-0.6f) // Deep Background: Map, terrain, bezels
#define STEREO_DEPTH_MID_FOCAL  ( 0.0f) // Focal Plane: 3D chassis, centerlines, Mii
#define STEREO_DEPTH_FG_POPOUT  (+0.5f) // Pop-Out HUD: Digital speedo, badges & alerts

typedef enum {
    TAB_GAUGES = 0,
    TAB_NAVIGATION,
    TAB_JUKEBOX_SYNTH,
    TAB_SAFETY_COACH,
    TAB_MII_COPILOT,
    TAB_SERVICE,
    TAB_SCALE,
    TAB_STYLES,
    TAB_CONTROLS,
    TAB_SHARE_QR,
    TAB_POWER,
    TAB_COUNT
} bottom_tab_t;

void ui_init(void);
void ui_cleanup(void);

// Render loops
void ui_prepare_baked_dials(const theme_palette_t* pal, const layout_config_t* cfg);
void ui_render_top_screen(gfxScreen_t screen, gfx3dSide_t side);
void ui_render_bottom_screen(void);

// First-boot Old/New 3DS Hardware Selector overlay
void ui_render_hw_selector_top(void);
void ui_render_hw_selector_bottom(void);
void ui_handle_hw_selector_input(touchPosition touch, u32 kDown);

// Touch & Key Input Handling
void ui_handle_touch(touchPosition touch, u32 kDown);
void ui_handle_keys(u32 kDown, u32 kHeld);
bottom_tab_t ui_get_active_tab(void);
void ui_cycle_tab(int delta);

#ifdef __cplusplus
}
#endif

#endif // UI_H
