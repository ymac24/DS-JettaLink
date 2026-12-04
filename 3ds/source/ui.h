#ifndef UI_H
#define UI_H

#include <3ds.h>
#include <citro2d.h>
#include "telemetry.h"
#include "theme.h"
#include "layout_manager.h"
#include "navigation.h"
#include "audio_player.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    TAB_GAUGES = 0,
    TAB_NAVIGATION,
    TAB_MUSIC_JUKEBOX,
    TAB_SCALE,
    TAB_STYLES,
    TAB_SHARE_QR,
    TAB_COUNT
} bottom_tab_t;

void ui_init(void);
void ui_cleanup(void);

// Render loops
void ui_render_top_screen(gfxScreen_t screen, gfx3dSide_t side);
void ui_render_bottom_screen(void);

// Touch & Key Input Handling
void ui_handle_touch(touchPosition touch, u32 kDown);
void ui_handle_keys(u32 kDown);

#ifdef __cplusplus
}
#endif

#endif // UI_H
