#ifndef LAYOUT_MANAGER_H
#define LAYOUT_MANAGER_H

#include <3ds.h>
#include "telemetry.h"
#include "theme.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LAYOUT_DUAL_DIAL = 0,         // Left Dial (RPM) + Right Dial (Speed) + Center MFA
    LAYOUT_QUAD_TILES = 1,        // 4 Large Digital Tiles with mini bar gauges
    LAYOUT_RACE_SWEEP = 2,        // Top Shift Light Bar + Center Speed + 4 Telemetry Blocks
    LAYOUT_TELEMETRY_GRID = 3,    // 6-8 Parameter Diagnostic Telemetry Grid
    LAYOUT_3D_CAR_MODEL = 4,      // Interactive 3D Jetta with Steerable Wheels & Opening Doors
    LAYOUT_DYNAMICS_RADAR = 5,    // Friction Circle G-Meter + 4-Wheel Speed & Slip Radar
    LAYOUT_5CYL_PENTAGRAM = 6,    // 2.5L 07K 5-Cylinder Combustion Health Pentagram
    LAYOUT_TRANSMISSION_HUD = 7,  // Aisin 09G Gear, ATF Temp & TCC Lockup Monitor
    LAYOUT_NAV_MAP_FULL = 8,      // Full-Screen Satellite Navigation Map + Turn Banner
    LAYOUT_NAV_SPLIT_CLUSTER = 9, // Split: Left Map/Turn HUD + Right 2.5L Engine Cluster
    LAYOUT_JUKEBOX_HUD = 10,      // Full SD Jukebox Media Player + Telemetry Strip
    LAYOUT_COUNT
} layout_style_id_t;

typedef struct {
    layout_style_id_t    style;
    dashboard_theme_id_t theme;
    units_system_t       units;
    connection_mode_t    conn_mode;
    
    // Configurable PID assignments for each gauge slot (Slot 0 to 7)
    obd_pid_id_t slot_pids[MAX_GAUGE_SLOTS];

    // Graphic Sizing and Scaling Options
    float gauge_scale;        // Scale factor for circular dial gauges (0.5x to 1.5x)
    float tile_scale;         // Scale factor for digital cards (0.5x to 1.5x)
    float text_scale;         // Global font scale factor (0.6x to 1.4x)
    float model_3d_scale;     // Scale factor for 3D Jetta model (0.5x to 2.0x)
    float shift_bar_scale;    // Scale factor for race shift LED bar (0.5x to 1.5x)
    float map_scale;          // Map rendering zoom/scale (0.5x to 1.5x)

    // Connection configuration
    char wifi_ssid[32];
    char target_ip[32];
    uint16_t target_port;
} layout_config_t;

void layout_init(void);
void layout_reset_defaults(void);
bool layout_load_from_sd(void);
bool layout_save_to_sd(void);

layout_config_t* layout_get_current(void);
void layout_set_style(layout_style_id_t style);
void layout_cycle_style(void);
void layout_set_slot_pid(int slot, obd_pid_id_t pid);
const char* layout_get_style_name(layout_style_id_t style);

// Scaling controls
void layout_adjust_gauge_scale(float delta);
void layout_adjust_text_scale(float delta);
void layout_adjust_model_scale(float delta);
void layout_adjust_shift_scale(float delta);
void layout_adjust_map_scale(float delta);

// QR Serialization / Deserialization
bool layout_export_qr_string(char* out_buf, size_t buf_len);
bool layout_import_qr_string(const char* in_str);

#ifdef __cplusplus
}
#endif

#endif // LAYOUT_MANAGER_H
