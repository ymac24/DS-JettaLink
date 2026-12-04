#ifndef QR_MANAGER_H
#define QR_MANAGER_H

#include <3ds.h>
#include <citro2d.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    QR_VIEW_NONE = 0,
    QR_VIEW_SHOW_CODE,
    QR_VIEW_SCAN_CAMERA
} qr_view_state_t;

void qr_manager_init(void);
void qr_manager_cleanup(void);

void qr_manager_show_current_layout(void);
void qr_manager_generate(const char* qr_str, const char* title);
void qr_manager_start_scanner(void);
void qr_manager_close(void);

bool qr_manager_import_from_file(const char* filepath);
const char* qr_manager_get_last_status(void);

qr_view_state_t qr_manager_get_state(void);
void qr_manager_render_bottom_screen(void);
void qr_manager_update(void);

#ifdef __cplusplus
}
#endif

#endif // QR_MANAGER_H
