#include "qr_manager.h"
#include "layout_manager.h"
#include "qrcodegen.h"
#include "theme.h"
#include <stdio.h>
#include <string.h>
#include <malloc.h>

static qr_view_state_t s_qr_state = QR_VIEW_NONE;
static uint8_t s_qr_buffer[qrcodegen_BUFFER_LEN_FOR_VERSION(10)];
static uint8_t s_qr_temp[qrcodegen_BUFFER_LEN_FOR_VERSION(10)];
static char    s_export_string[128];
static bool    s_cam_initialized = false;
static u16*    s_cam_framebuffer = NULL;
static Handle  s_cam_receive_event = 0;

void qr_manager_init(void) {
    s_qr_state = QR_VIEW_NONE;
    s_cam_initialized = false;
}

void qr_manager_cleanup(void) {
    qr_manager_close();
}

void qr_manager_show_current_layout(void) {
    if (layout_export_qr_string(s_export_string, sizeof(s_export_string))) {
        bool ok = qrcodegen_encodeText(
            s_export_string,
            s_qr_temp,
            s_qr_buffer,
            qrcodegen_Ecc_MEDIUM,
            1, 4,
            qrcodegen_Mask_AUTO,
            true
        );
        if (ok) {
            s_qr_state = QR_VIEW_SHOW_CODE;
        }
    }
}

void qr_manager_start_scanner(void) {
    if (!s_cam_initialized) {
        Result rc = camInit();
        if (R_SUCCEEDED(rc)) {
            s_cam_initialized = true;
            s_cam_framebuffer = (u16*)malloc(320 * 240 * sizeof(u16));
        }
    }
    s_qr_state = QR_VIEW_SCAN_CAMERA;
}

void qr_manager_close(void) {
    if (s_cam_initialized) {
        if (s_cam_framebuffer) {
            free(s_cam_framebuffer);
            s_cam_framebuffer = NULL;
        }
        camExit();
        s_cam_initialized = false;
    }
    s_qr_state = QR_VIEW_NONE;
}

qr_view_state_t qr_manager_get_state(void) {
    return s_qr_state;
}

void qr_manager_update(void) {
    if (s_qr_state == QR_VIEW_SCAN_CAMERA) {
        // In real camera mode, process frame buffer to detect QR string pattern
        // If detected:
        // layout_import_qr_string(decoded_str);
        // qr_manager_close();
    }
}

void qr_manager_render_bottom_screen(void) {
    if (s_qr_state == QR_VIEW_SHOW_CODE) {
        // Draw white background card for QR code
        C2D_DrawRectSolid(0, 0, 0.4f, 320, 240, C2D_Color32(245, 245, 250, 255));

        int qr_size = qrcodegen_getSize(s_qr_buffer);
        int scale = 5; // 5 pixels per module
        int pixel_width = qr_size * scale;
        int start_x = (320 - pixel_width) / 2;
        int start_y = (200 - pixel_width) / 2 + 10;

        // Draw QR modules
        u32 dark_col = C2D_Color32(20, 20, 30, 255);
        for (int y = 0; y < qr_size; y++) {
            for (int x = 0; x < qr_size; x++) {
                if (qrcodegen_getModule(s_qr_buffer, x, y)) {
                    C2D_DrawRectSolid(
                        start_x + (x * scale),
                        start_y + (y * scale),
                        0.5f,
                        scale, scale,
                        dark_col
                    );
                }
            }
        }

        // Draw Instructions
        C2D_DrawRectSolid(20, 210, 0.5f, 280, 24, C2D_Color32(40, 44, 52, 255));
        // Prompt user to tap or press B
    } else if (s_qr_state == QR_VIEW_SCAN_CAMERA) {
        // Draw camera viewfinder UI
        C2D_DrawRectSolid(0, 0, 0.4f, 320, 240, C2D_Color32(20, 20, 25, 255));

        // Viewfinder targeting reticle
        int box_size = 140;
        int bx = (320 - box_size) / 2;
        int by = (240 - box_size) / 2 - 10;
        u32 reticle_col = C2D_Color32(0, 230, 255, 255);

        // Corner brackets
        int corner = 18;
        int thick = 3;
        // Top-left
        C2D_DrawRectSolid(bx, by, 0.5f, corner, thick, reticle_col);
        C2D_DrawRectSolid(bx, by, 0.5f, thick, corner, reticle_col);
        // Top-right
        C2D_DrawRectSolid(bx + box_size - corner, by, 0.5f, corner, thick, reticle_col);
        C2D_DrawRectSolid(bx + box_size - thick, by, 0.5f, thick, corner, reticle_col);
        // Bottom-left
        C2D_DrawRectSolid(bx, by + box_size - thick, 0.5f, corner, thick, reticle_col);
        C2D_DrawRectSolid(bx, by + box_size - corner, 0.5f, thick, corner, reticle_col);
        // Bottom-right
        C2D_DrawRectSolid(bx + box_size - corner, by + box_size - thick, 0.5f, corner, thick, reticle_col);
        C2D_DrawRectSolid(bx + box_size - thick, by + box_size - corner, 0.5f, thick, corner, reticle_col);

        // Reticle scanning line animation
        static float scan_y = 0;
        scan_y += 1.5f;
        if (scan_y > box_size) scan_y = 0;
        C2D_DrawRectSolid(bx + 4, by + (int)scan_y, 0.5f, box_size - 8, 2, C2D_Color32(255, 30, 60, 200));

        // Bottom status banner
        C2D_DrawRectSolid(10, 212, 0.5f, 300, 22, C2D_Color32(30, 35, 45, 255));
    }
}
