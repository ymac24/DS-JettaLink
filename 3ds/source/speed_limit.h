#ifndef SPEED_LIMIT_H
#define SPEED_LIMIT_H

#include <3ds.h>
#include <citro2d.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SPEED_LIMIT_SOURCE_AUTO = 0,    // Automatic from GPS OpenStreetMap / Camera DB
    SPEED_LIMIT_SOURCE_MANUAL = 1   // Driver override
} speed_limit_source_t;

typedef enum {
    SPEED_STATUS_LEGAL = 0,         // Within speed limit
    SPEED_STATUS_CAUTION = 1,       // 1 - 4 MPH over limit
    SPEED_STATUS_EXCEEDED = 2       // 5+ MPH over limit (Waze Red Alert)
} speed_limit_alert_status_t;

typedef struct {
    bool enabled;                          // Master toggle
    speed_limit_source_t source_mode;
    int  posted_limit_mph;                 // E.g. 25, 35, 45, 55, 65, 70
    int  overspeed_delta_mph;              // Current speed - Posted limit
    speed_limit_alert_status_t alert_state;
    
    // Visual Pulse & Animation
    float pulse_anim;                      // Flashing phase (0.0f to 1.0f)
    bool  audio_chime_triggered;
    uint32_t last_chime_time;

    // Road info
    char road_name[32];
} waze_speed_limit_state_t;

void speed_limit_init(void);
void speed_limit_cleanup(void);
void speed_limit_update(float current_speed_mph, float gps_lat, float gps_lon);

// Controls
void speed_limit_toggle(void);
void speed_limit_set_manual(int limit_mph);
void speed_limit_set_auto(void);
void speed_limit_cycle_standard(void); // Cycles: 25 -> 35 -> 45 -> 55 -> 65 -> 70 -> Auto

// Rendering
void speed_limit_render_badge(float x, float y, float scale, float current_speed_mph);

const waze_speed_limit_state_t* speed_limit_get_state(void);

extern waze_speed_limit_state_t g_speed_limit;

#ifdef __cplusplus
}
#endif

#endif // SPEED_LIMIT_H
