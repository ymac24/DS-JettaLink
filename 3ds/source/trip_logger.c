#include "trip_logger.h"
#include <stdio.h>
#include <string.h>

#define TRIP_LOG_PATH "sdmc:/3ds/jetta_telemetry_v3_2_bluetooth/trip_blackbox.csv"

trip_logger_state_t g_trip_logger;

static trip_sample_t s_ring[TRIP_RING_CAPACITY];
static uint32_t      s_head = 0;
static uint32_t      s_tail = 0;
static uint32_t      s_count = 0;
static uint32_t      s_last_push_ms = 0;
static bool          s_header_written = false;
static LightLock     s_ring_lock;

static void write_batch_to_sd(const trip_sample_t* batch, uint32_t n) {
    if (!batch || n == 0) return;

    if (!s_header_written) {
        FILE* chk = fopen(TRIP_LOG_PATH, "r");
        if (chk) {
            s_header_written = true;
            fclose(chk);
        }
    }

    FILE* f = fopen(TRIP_LOG_PATH, "a");
    if (!f) return;

    if (!s_header_written) {
        fprintf(f, "timestamp_ms,rpm,speed_mph,throttle_pct,coolant_c,atf_c,ecu_v,lat,lon,grade_pct\n");
        s_header_written = true;
    }

    for (uint32_t i = 0; i < n; i++) {
        fprintf(f, "%lu,%.0f,%.1f,%.1f,%.1f,%.1f,%.2f,%.6f,%.6f,%.1f\n",
                (unsigned long)batch[i].timestamp_ms,
                batch[i].rpm,
                batch[i].speed_mph,
                batch[i].throttle_pct,
                batch[i].coolant_c,
                batch[i].atf_c,
                batch[i].ecu_v,
                batch[i].lat,
                batch[i].lon,
                batch[i].grade_pct);
    }

    fclose(f);
}

void trip_logger_init(void) {
    memset(&g_trip_logger, 0, sizeof(g_trip_logger));
    memset(s_ring, 0, sizeof(s_ring));
    LightLock_Init(&s_ring_lock);
    s_head = 0;
    s_tail = 0;
    s_count = 0;
    s_last_push_ms = 0;
    s_header_written = false;
    g_trip_logger.enabled = false; // STRICT DEFAULT: OFF
    strncpy(g_trip_logger.status_str, "Trip Log: OFF", sizeof(g_trip_logger.status_str) - 1);
}

void trip_logger_cleanup(void) {
    trip_logger_flush_all();
}

void trip_logger_set_enabled(bool enabled) {
    if (g_trip_logger.enabled && !enabled) {
        trip_logger_flush_all();
    }
    g_trip_logger.enabled = enabled;
    snprintf(g_trip_logger.status_str, sizeof(g_trip_logger.status_str),
             enabled ? "Trip Log: 5Hz (%lu)" : "Trip Log: OFF",
             (unsigned long)g_trip_logger.total_logged);
}

void trip_logger_toggle(void) {
    trip_logger_set_enabled(!g_trip_logger.enabled);
}

bool trip_logger_is_enabled(void) {
    return g_trip_logger.enabled;
}

void trip_logger_push_sample(uint32_t now_ms, float rpm, float speed_mph, float throttle_pct,
                             float coolant_c, float atf_c, float ecu_v,
                             float lat, float lon, float grade_pct) {
    if (!g_trip_logger.enabled) return;
    if (now_ms - s_last_push_ms < 200) return; // 5 Hz ring capture
    s_last_push_ms = now_ms;

    trip_sample_t s;
    s.timestamp_ms = now_ms;
    s.rpm          = rpm;
    s.speed_mph    = speed_mph;
    s.throttle_pct = throttle_pct;
    s.coolant_c    = coolant_c;
    s.atf_c        = atf_c;
    s.ecu_v        = ecu_v;
    s.lat          = lat;
    s.lon          = lon;
    s.grade_pct    = grade_pct;

    LightLock_Lock(&s_ring_lock);
    if (s_count >= TRIP_RING_CAPACITY) {
        // Overwrite oldest entry when ring is saturated
        s_tail = (s_tail + 1) % TRIP_RING_CAPACITY;
        s_count--;
    }
    s_ring[s_head] = s;
    s_head = (s_head + 1) % TRIP_RING_CAPACITY;
    s_count++;
    g_trip_logger.buffered_count = s_count;
    LightLock_Unlock(&s_ring_lock);
}

static void drain_ring_batch(uint32_t min_threshold) {
    trip_sample_t local_batch[64];

    while (1) {
        uint32_t to_copy = 0;

        LightLock_Lock(&s_ring_lock);
        if (s_count < min_threshold || s_count == 0) {
            g_trip_logger.buffered_count = s_count;
            LightLock_Unlock(&s_ring_lock);
            break;
        }
        to_copy = (s_count > 64) ? 64 : s_count;
        for (uint32_t i = 0; i < to_copy; i++) {
            local_batch[i] = s_ring[(s_tail + i) % TRIP_RING_CAPACITY];
        }
        s_tail = (s_tail + to_copy) % TRIP_RING_CAPACITY;
        s_count -= to_copy;
        g_trip_logger.buffered_count = s_count;
        LightLock_Unlock(&s_ring_lock);

        write_batch_to_sd(local_batch, to_copy);

        LightLock_Lock(&s_ring_lock);
        g_trip_logger.total_logged += to_copy;
        LightLock_Unlock(&s_ring_lock);
    }

    if (g_trip_logger.enabled) {
        snprintf(g_trip_logger.status_str, sizeof(g_trip_logger.status_str),
                 "Trip Log: 5Hz (%lu)", (unsigned long)g_trip_logger.total_logged);
    }
}

void trip_logger_flush_if_needed(void) {
    drain_ring_batch(32);
}

void trip_logger_flush_all(void) {
    drain_ring_batch(1);
}
