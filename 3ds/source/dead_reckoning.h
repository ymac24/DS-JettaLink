#ifndef DEAD_RECKONING_H
#define DEAD_RECKONING_H

#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool enabled;
    bool imu_initialized;
    bool dr_active;

    float fused_lat;
    float fused_lon;
    float fused_heading_deg;
    float fused_speed_mps;

    // Derived G-forces from 3DS accelerometer fallback when CAN G-forces absent
    float fused_lat_g;
    float fused_lon_g;

    float gyro_yaw_rate_dps;
    float gyro_bias_z;

    float dr_distance_m;
    float dr_elapsed_sec;

    float kalman_cov_m;
    float kalman_gain_pos;

    char status_str[48];
} dead_reckoning_state_t;

void dead_reckoning_init(void);
void dead_reckoning_cleanup(void);
void dead_reckoning_update(float gps_lat, float gps_lon, float gps_heading,
                           bool gps_fix, int gps_sats,
                           float can_speed_kmh, float steering_deg, float dt_sec);

void dead_reckoning_toggle(void);
void dead_reckoning_set_enabled(bool enabled);
bool dead_reckoning_is_enabled(void);

float dead_reckoning_get_lat(void);
float dead_reckoning_get_lon(void);
float dead_reckoning_get_heading(void);

extern dead_reckoning_state_t g_dead_reckoning;

#ifdef __cplusplus
}
#endif

#endif // DEAD_RECKONING_H
