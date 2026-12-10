#include "qr_manager.h"
#include "layout_manager.h"
#include "qrcodegen.h"
#include "theme.h"
#include <stdio.h>
#include <string.h>
#include <malloc.h>

#define QR_MAX_VERSION 12

static qr_view_state_t s_qr_state = QR_VIEW_NONE;
static uint8_t s_qr_buffer[qrcodegen_BUFFER_LEN_FOR_VERSION(QR_MAX_VERSION)];
static uint8_t s_qr_temp[qrcodegen_BUFFER_LEN_FOR_VERSION(QR_MAX_VERSION)];
static char    s_export_string[512];
static char    s_qr_title[64] = "VW JETTA PRO V2.4 CONFIG";
static char    s_last_status[128] = "Status: Ready";
static bool    s_cam_initialized = false;
static u16*    s_cam_framebuffer = NULL;
static C2D_TextBuf s_qr_text_buf = NULL;

static void qr_draw_label(float x, float y, float z, float size, u32 color, const char* str) {
    if (!s_qr_text_buf) s_qr_text_buf = C2D_TextBufNew(256);
    if (!s_qr_text_buf || !str) return;
    C2D_Text text;
    C2D_TextBufClear(s_qr_text_buf);
    C2D_TextParse(&text, s_qr_text_buf, str);
    C2D_TextOptimize(&text);
    C2D_DrawText(&text, C2D_WithColor, x, y, z, size, size, color);
}

void qr_manager_init(void) {
    s_qr_state = QR_VIEW_NONE;
    s_cam_initialized = false;
    snprintf(s_last_status, sizeof(s_last_status), "Status: Ready");
}

void qr_manager_cleanup(void) {
    qr_manager_close();
    if (s_qr_text_buf) {
        C2D_TextBufDelete(s_qr_text_buf);
        s_qr_text_buf = NULL;
    }
}

void qr_manager_generate(const char* qr_str, const char* title) {
    if (!qr_str) return;
    strncpy(s_export_string, qr_str, sizeof(s_export_string) - 1);
    s_export_string[sizeof(s_export_string) - 1] = '\0';
    if (title) {
        strncpy(s_qr_title, title, sizeof(s_qr_title) - 1);
        s_qr_title[sizeof(s_qr_title) - 1] = '\0';
    }

    bool ok = qrcodegen_encodeText(
        s_export_string,
        s_qr_temp,
        s_qr_buffer,
        qrcodegen_Ecc_MEDIUM,
        1, QR_MAX_VERSION,
        qrcodegen_Mask_AUTO,
        true
    );
    if (ok) {
        s_qr_state = QR_VIEW_SHOW_CODE;
        snprintf(s_last_status, sizeof(s_last_status), "QR Generated: %d bytes (VW32 format)", (int)strlen(s_export_string));
    } else {
        snprintf(s_last_status, sizeof(s_last_status), "Error generating QR code!");
    }
}

void qr_manager_show_current_layout(void) {
    if (layout_export_qr_string(s_export_string, sizeof(s_export_string))) {
        qr_manager_generate(s_export_string, "VW JETTA v3.2_BLUETOOTH CONFIG");
    }
}

bool qr_manager_import_from_file(const char* filepath) {
    const char* path = filepath ? filepath : "sdmc:/3ds/jetta_telemetry_v3_2_bluetooth/import_qr.txt";
    FILE* f = fopen(path, "r");
    if (!f) {
        snprintf(s_last_status, sizeof(s_last_status), "File not found: %s", path);
        return false;
    }
    char buf[512];
    if (!fgets(buf, sizeof(buf), f)) {
        fclose(f);
        snprintf(s_last_status, sizeof(s_last_status), "Failed to read QR string from file!");
        return false;
    }
    fclose(f);

    size_t len = strlen(buf);
    while (len > 0 && (buf[len - 1] == '\r' || buf[len - 1] == '\n' || buf[len - 1] == ' ')) {
        buf[len - 1] = '\0';
        len--;
    }

    bool ok = layout_import_qr_string(buf);
    if (ok) {
        snprintf(s_last_status, sizeof(s_last_status), "Imported All Features Successfully!");
    } else {
        snprintf(s_last_status, sizeof(s_last_status), "Import Failed: Invalid QR format!");
    }
    return ok;
}

const char* qr_manager_get_last_status(void) {
    return s_last_status;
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
    snprintf(s_last_status, sizeof(s_last_status), "Scanning via Camera...");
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
        // Camera frame processing
    }
}

void qr_manager_render_bottom_screen(void) {
    if (s_qr_state == QR_VIEW_SHOW_CODE) {
        C2D_DrawRectSolid(0, 0, 0.4f, 320, 240, C2D_Color32(245, 245, 250, 255));

        qr_draw_label(16, 6, 0.5f, 0.36f, C2D_Color32(20, 25, 40, 255), s_qr_title);

        int qr_size = qrcodegen_getSize(s_qr_buffer);
        int max_h = 164;
        int scale = max_h / qr_size;
        if (scale < 1) scale = 1;
        if (scale > 4) scale = 4;
        int pixel_width = qr_size * scale;
        int start_x = (320 - pixel_width) / 2;
        int start_y = (200 - pixel_width) / 2 + 10;

        // White quiet zone border around QR code
        C2D_DrawRectSolid(start_x - 6, start_y - 6, 0.45f, pixel_width + 12, pixel_width + 12, C2D_Color32(255, 255, 255, 255));

        u32 dark_col = C2D_Color32(18, 20, 30, 255);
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

        C2D_DrawRectSolid(20, 210, 0.5f, 280, 24, C2D_Color32(35, 45, 65, 255));
        qr_draw_label(60, 215, 0.5f, 0.33f, C2D_Color32(255, 255, 255, 255), "TAP ANYWHERE TO CLOSE");
    } else if (s_qr_state == QR_VIEW_SCAN_CAMERA) {
        C2D_DrawRectSolid(0, 0, 0.4f, 320, 240, C2D_Color32(20, 20, 25, 255));

        qr_draw_label(16, 6, 0.5f, 0.36f, C2D_Color32(0, 220, 255, 255), "CAMERA QR CODE SCANNER");

        int box_size = 140;
        int bx = (320 - box_size) / 2;
        int by = (240 - box_size) / 2 - 10;
        u32 reticle_col = C2D_Color32(0, 230, 255, 255);

        int corner = 18;
        int thick = 3;
        C2D_DrawRectSolid(bx, by, 0.5f, corner, thick, reticle_col);
        C2D_DrawRectSolid(bx, by, 0.5f, thick, corner, reticle_col);
        C2D_DrawRectSolid(bx + box_size - corner, by, 0.5f, corner, thick, reticle_col);
        C2D_DrawRectSolid(bx + box_size - thick, by, 0.5f, thick, corner, reticle_col);
        C2D_DrawRectSolid(bx, by + box_size - thick, 0.5f, corner, thick, reticle_col);
        C2D_DrawRectSolid(bx, by + box_size - corner, 0.5f, thick, corner, reticle_col);
        C2D_DrawRectSolid(bx + box_size - corner, by + box_size - thick, 0.5f, corner, thick, reticle_col);
        C2D_DrawRectSolid(bx + box_size - thick, by + box_size - corner, 0.5f, thick, corner, reticle_col);

        static float scan_y = 0;
        scan_y += 1.5f;
        if (scan_y > box_size) scan_y = 0;
        C2D_DrawRectSolid(bx + 4, by + (int)scan_y, 0.5f, box_size - 8, 2, C2D_Color32(255, 30, 60, 200));

        C2D_DrawRectSolid(10, 212, 0.5f, 300, 22, C2D_Color32(30, 35, 45, 255));
        qr_draw_label(45, 216, 0.5f, 0.32f, C2D_Color32(255, 255, 255, 255), "TAP ANYWHERE TO EXIT SCANNER");
    }
}
