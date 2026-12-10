#ifndef TRIP_LOGGER_H
#define TRIP_LOGGER_H

#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TRIP_RING_CAPACITY 256

typedef struct {
    uint32_t timestamp_ms;
    float    rpm;
    float    speed_mph;
    float    throttle_pct;
    float    coolant_c;
    float    atf_c;
    float    ecu_v;
    float    lat;
    float    lon;
    float    grade_pct;
} trip_sample_t;

typedef struct {
    bool     enabled; // STRICT DEFAULT: OFF (on-request blackbox logging)
    uint32_t total_logged;
    uint32_t buffered_count;
    char     status_str[48];
} trip_logger_state_t;

extern trip_logger_state_t g_trip_logger;

void trip_logger_init(void);
void trip_logger_cleanup(void);
void trip_logger_toggle(void);
void trip_logger_set_enabled(bool enabled);
bool trip_logger_is_enabled(void);

void trip_logger_push_sample(uint32_t now_ms, float rpm, float speed_mph, float throttle_pct,
                             float coolant_c, float atf_c, float ecu_v,
                             float lat, float lon, float grade_pct);
void trip_logger_flush_if_needed(void);
void trip_logger_flush_all(void);

#ifdef __cplusplus
}
#endif

#endif // TRIP_LOGGER_H
