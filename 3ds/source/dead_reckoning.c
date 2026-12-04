#include "dead_reckoning.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define DEG2RAD (3.14159265358979323846f / 180.0f)
#define EARTH_RADIUS_M 6371000.0f
#define JETTA_WHEELBASE_M 2.651f
#define STEERING_RATIO 16.4f

dead_reckoning_state_t g_dead_reckoning;

static bool s_has_initial_fix = false;

static float wrap_heading_360(float deg) {
    float r = fmodf(deg, 360.0f);
    if (r < 0.0f) r += 360.0f;
    return r;
}

static float shortest_angle_diff(float target, float current) {
    float diff = fmodf(target - current + 540.0f, 360.0f) - 180.0f;
    return diff;
}

void dead_reckoning_init(void) {
    memset(&g_dead_reckoning, 0, sizeof(g_dead_reckoning));
    g_dead_reckoning.enabled = true;
    g_dead_reckoning.fused_lat = 30.2672f;
    g_dead_reckoning.fused_lon = -97.7431f;
    g_dead_reckoning.fused_heading_deg = 90.0f;
    g_dead_reckoning.kalman_cov_m = 5.0f;
    g_dead_reckoning.kalman_gain_pos = 0.5f;
    s_has_initial_fix = false;

    Result rc_acc = HIDUSER_EnableAccelerometer();
    Result rc_gyr = HIDUSER_EnableGyroscope();
    g_dead_reckoning.imu_initialized = (R_SUCCEEDED(rc_acc) && R_SUCCEEDED(rc_gyr));

    strncpy(g_dead_reckoning.status_str, "IMU+CAN Ready", sizeof(g_dead_reckoning.status_str) - 1);
}

void dead_reckoning_cleanup(void) {
    if (g_dead_reckoning.imu_initialized) {
        HIDUSER_DisableGyroscope();
        HIDUSER_DisableAccelerometer();
        g_dead_reckoning.imu_initialized = false;
    }
}

void dead_reckoning_set_enabled(bool enabled) {
    g_dead_reckoning.enabled = enabled;
    if (!enabled && g_dead_reckoning.imu_initialized) {
        HIDUSER_DisableGyroscope();
        HIDUSER_DisableAccelerometer();
        g_dead_reckoning.imu_initialized = false;
    } else if (enabled && !g_dead_reckoning.imu_initialized) {
        Result rc_acc = HIDUSER_EnableAccelerometer();
        Result rc_gyr = HIDUSER_EnableGyroscope();
        g_dead_reckoning.imu_initialized = (R_SUCCEEDED(rc_acc) && R_SUCCEEDED(rc_gyr));
    }
}

void dead_reckoning_toggle(void) {
    dead_reckoning_set_enabled(!g_dead_reckoning.enabled);
}

bool dead_reckoning_is_enabled(void) {
    return g_dead_reckoning.enabled;
}

float dead_reckoning_get_lat(void) {
    return g_dead_reckoning.fused_lat;
}

float dead_reckoning_get_lon(void) {
    return g_dead_reckoning.fused_lon;
}

float dead_reckoning_get_heading(void) {
    return g_dead_reckoning.fused_heading_deg;
}

void dead_reckoning_update(float gps_lat, float gps_lon, float gps_heading,
                           bool gps_fix, int gps_sats,
                           float can_speed_kmh, float steering_deg, float dt_sec) {
    if (dt_sec <= 0.0f || dt_sec > 0.5f) dt_sec = 0.02f;

    bool valid_gps = (gps_fix && gps_sats >= 4 && (gps_lat != 0.0f || gps_lon != 0.0f));

    if (!s_has_initial_fix && (gps_lat != 0.0f || gps_lon != 0.0f)) {
        g_dead_reckoning.fused_lat = gps_lat;
        g_dead_reckoning.fused_lon = gps_lon;
        g_dead_reckoning.fused_heading_deg = wrap_heading_360(gps_heading);
        s_has_initial_fix = true;
    }

    if (!g_dead_reckoning.enabled) {
        if (valid_gps) {
            g_dead_reckoning.fused_lat = gps_lat;
            g_dead_reckoning.fused_lon = gps_lon;
            g_dead_reckoning.fused_heading_deg = wrap_heading_360(gps_heading);
        }
        g_dead_reckoning.dr_active = false;
        strncpy(g_dead_reckoning.status_str, "DR OFF (GPS RAW)", sizeof(g_dead_reckoning.status_str) - 1);
        return;
    }

    // 1. Sample 3DS Built-in Accelerometer & Gyroscope
    accelVector accel = { 0, 0, 0 };
    angularRate gyro  = { 0, 0, 0 };
    if (g_dead_reckoning.imu_initialized) {
        hidAccelRead(&accel);
        hidGyroRead(&gyro);
    }

    // Standard 3DS accel sensitivity ~ 512 LSB/G (approx orientation mounted upright in dash)
    g_dead_reckoning.fused_lat_g = (float)accel.x / 512.0f;
    g_dead_reckoning.fused_lon_g = (float)accel.z / 512.0f;

    // Auto-calibrate gyroscope bias while vehicle is stationary
    if (can_speed_kmh < 1.5f) {
        g_dead_reckoning.gyro_bias_z = (g_dead_reckoning.gyro_bias_z * 0.96f) + ((float)gyro.z * 0.04f);
    }

    // Convert raw gyro Z-axis counts to deg/sec (14.375 LSB/(deg/s))
    float raw_yaw_dps = ((float)gyro.z - g_dead_reckoning.gyro_bias_z) / 14.375f;
    if (fabsf(raw_yaw_dps) < 0.35f) raw_yaw_dps = 0.0f; // Deadband thermal drift

    // Kinematic bicycle model yaw rate from CAN speed + steering angle
    float speed_mps = can_speed_kmh / 3.6f;
    g_dead_reckoning.fused_speed_mps = speed_mps;
    float wheel_rad = (steering_deg / STEERING_RATIO) * DEG2RAD;
    float kin_yaw_dps = (speed_mps / JETTA_WHEELBASE_M) * tanf(wheel_rad) * (180.0f / 3.14159265f);

    // Sensor fusion between 3DS gyro & CAN steering kinematics
    if (fabsf(raw_yaw_dps) > 1.0f) {
        g_dead_reckoning.gyro_yaw_rate_dps = (raw_yaw_dps * 0.75f) + (kin_yaw_dps * 0.25f);
    } else {
        g_dead_reckoning.gyro_yaw_rate_dps = (kin_yaw_dps * 0.80f) + (raw_yaw_dps * 0.20f);
    }

    // 2. Kalman Prediction Step (Propagate Position & Heading using CAN Speed + IMU)
    g_dead_reckoning.fused_heading_deg = wrap_heading_360(
        g_dead_reckoning.fused_heading_deg + (g_dead_reckoning.gyro_yaw_rate_dps * dt_sec)
    );

    float disp_m = speed_mps * dt_sec;
    float h_rad = g_dead_reckoning.fused_heading_deg * DEG2RAD;
    float d_north_m = disp_m * cosf(h_rad);
    float d_east_m  = disp_m * sinf(h_rad);

    float cos_lat = cosf(g_dead_reckoning.fused_lat * DEG2RAD);
    if (fabsf(cos_lat) < 0.05f) cos_lat = 0.05f;

    float d_lat_deg = (d_north_m / EARTH_RADIUS_M) * (180.0f / 3.14159265f);
    float d_lon_deg = (d_east_m / (EARTH_RADIUS_M * cos_lat)) * (180.0f / 3.14159265f);

    g_dead_reckoning.fused_lat += d_lat_deg;
    g_dead_reckoning.fused_lon += d_lon_deg;

    // Grow position covariance during prediction
    g_dead_reckoning.kalman_cov_m += (0.04f * disp_m) + (0.02f * dt_sec);
    if (g_dead_reckoning.kalman_cov_m > 120.0f) g_dead_reckoning.kalman_cov_m = 120.0f;

    // 3. Kalman Measurement Update Step (When Satellite GPS Fix Available)
    if (valid_gps) {
        float meas_var = (gps_sats >= 7) ? 3.5f : 6.0f;
        float k = g_dead_reckoning.kalman_cov_m / (g_dead_reckoning.kalman_cov_m + meas_var);
        g_dead_reckoning.kalman_gain_pos = k;

        g_dead_reckoning.fused_lat += k * (gps_lat - g_dead_reckoning.fused_lat);
        g_dead_reckoning.fused_lon += k * (gps_lon - g_dead_reckoning.fused_lon);

        if (can_speed_kmh > 8.0f) {
            float h_err = shortest_angle_diff(gps_heading, g_dead_reckoning.fused_heading_deg);
            g_dead_reckoning.fused_heading_deg = wrap_heading_360(g_dead_reckoning.fused_heading_deg + (k * 0.65f * h_err));
        }

        g_dead_reckoning.kalman_cov_m = (1.0f - k) * g_dead_reckoning.kalman_cov_m;
        g_dead_reckoning.dr_active = false;
        g_dead_reckoning.dr_distance_m = 0.0f;
        g_dead_reckoning.dr_elapsed_sec = 0.0f;
        snprintf(g_dead_reckoning.status_str, sizeof(g_dead_reckoning.status_str), "GPS+IMU FUSED (%d Sats)", gps_sats);
    } else {
        // Tunnel / Urban Canyon Dead-Reckoning Active!
        g_dead_reckoning.dr_active = true;
        g_dead_reckoning.dr_distance_m += disp_m;
        g_dead_reckoning.dr_elapsed_sec += dt_sec;
        snprintf(g_dead_reckoning.status_str, sizeof(g_dead_reckoning.status_str),
                 "DR ACTIVE (%.0fm / %.0fs)", g_dead_reckoning.dr_distance_m, g_dead_reckoning.dr_elapsed_sec);
    }
}
