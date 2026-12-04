#include <3ds.h>
#include <citro2d.h>
#include <citro3d.h>
#include <stdio.h>
#include "telemetry.h"
#include "theme.h"
#include "layout_manager.h"
#include "ui.h"
#include "qr_manager.h"

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;

    // Initialize 3DS subsystems
    gfxInitDefault();
    gfxSet3D(true); // Enable stereoscopic 3D rendering support

    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();

    // Create render targets for Top Screen (Left & Right 3D buffers) and Bottom Screen
    C3D_RenderTarget* top_left  = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    C3D_RenderTarget* top_right = C2D_CreateScreenTarget(GFX_TOP, GFX_RIGHT);
    C3D_RenderTarget* bottom    = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);

    // Initialize Modules
    layout_init();
    theme_init();
    ui_init();
    qr_manager_init();
    telemetry_init();

    // Main App Loop
    while (aptMainLoop()) {
        // Read Controller Inputs
        hidScanInput();
        u32 kDown = hidKeysDown();
        u32 kHeld = hidKeysHeld();

        // Exit on START button
        if (kDown & KEY_START) {
            break;
        }

        touchPosition touch;
        hidTouchRead(&touch);

        // Update telemetry data streams
        telemetry_update();
        qr_manager_update();

        // Handle user interaction
        ui_handle_keys(kDown);
        ui_handle_touch(touch, kDown);

        // Render Frame
        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);

        // 1. Render Top Screen (Left Eye)
        C2D_TargetClear(top_left, C2D_Color32(10, 10, 10, 255));
        C2D_SceneBegin(top_left);
        ui_render_top_screen(GFX_TOP, GFX_LEFT);

        // 2. Render Top Screen (Right Eye for 3D depth if slider > 0)
        float slider = osGet3DSliderState();
        if (slider > 0.0f) {
            C2D_TargetClear(top_right, C2D_Color32(10, 10, 10, 255));
            C2D_SceneBegin(top_right);
            ui_render_top_screen(GFX_TOP, GFX_RIGHT);
        }

        // 3. Render Bottom Touchscreen
        C2D_TargetClear(bottom, C2D_Color32(15, 15, 20, 255));
        C2D_SceneBegin(bottom);
        ui_render_bottom_screen();

        C3D_FrameEnd();
    }

    // Clean exit
    telemetry_cleanup();
    qr_manager_cleanup();
    ui_cleanup();

    C2D_Fini();
    C3D_Fini();
    gfxExit();

    return 0;
}
