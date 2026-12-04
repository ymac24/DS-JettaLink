#ifndef LAYOUT_MANAGER_H
#define LAYOUT_MANAGER_H

#include <3ds.h>
#include "telemetry.h"
#include "theme.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LAYOUT_DUAL_DIAL = 0,    // Left Dial (RPM) + Right Dial (Speed) + Center MFA
    LAYOUT_QUAD_TILES = 1,   // 4 Large Digital Tiles with mini bar gauges
    LAYOUT_RACE_SWEEP = 2,   // Top Shift Light Bar + Center Speed + 4 Telemetry Blocks
    LAYOUT_TELEMETRY_GRID = 3,// 6-8 Parameter Diagnostic Telemetry Grid
    LAYOUT_COUNT
} layout_style_id_t;

typedef struct {
    layout_style_id_t   style;
    dashboard_theme_id_t theme;
    units_system_t      units;
    connection_mode_t   conn_mode;
    
    // Configurable PID assignments for each gauge slot (Slot 0 to 7)
    obd_pid_id_t slot_pids[MAX_GAUGE_SLOTS];

    // Connection configuration
    char wifi_ssid[32];
    char target_ip[32];
    uint16_t target_port;
} layout_config_t;

void layout_init(void);
void layout_reset_defaults(void);
bool layout_load_from_sd(void);
bool layout_save_to_sd(void);

// Layout manipulation
layout_config_t* layout_get_current(void);
void layout_set_style(layout_style_id_t style);
void layout_cycle_style(void);
void layout_set_slot_pid(int slot, obd_pid_id_t pid);
const char* layout_get_style_name(layout_style_id_t style);

// QR Serialization / Deserialization
bool layout_export_qr_string(char* out_buf, size_t buf_len);
bool layout_import_qr_string(const char* in_str);

#ifdef __cplusplus
}
#endif

#endif // LAYOUT_MANAGER_H
