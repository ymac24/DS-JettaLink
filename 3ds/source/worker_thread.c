#include "worker_thread.h"
#include "telemetry.h"
#include "sound_synth.h"
#include "trip_logger.h"
#include "audio_player.h"
#include "media_bridge.h"
#include "bt_bridge.h"
#include <string.h>

static Thread    s_worker_thread = NULL;
static volatile bool s_worker_running = false;
static LightLock s_worker_lock;

static struct {
    float rpm;
    float throttle_pct;
    float map_kpa;
    int   current_gear;
    float speed_mph;
    float lat_g;
    bool  parked_mode;
} s_shared_state;

static void worker_thread_entry(void* arg) {
    (void)arg;
    while (s_worker_running) {
        telemetry_update();

        LightLock_Lock(&s_worker_lock);
        float rpm          = s_shared_state.rpm;
        float throttle_pct = s_shared_state.throttle_pct;
        float map_kpa      = s_shared_state.map_kpa;
        int   gear         = s_shared_state.current_gear;
        float speed_mph    = s_shared_state.speed_mph;
        float lat_g        = s_shared_state.lat_g;
        bool  parked       = s_shared_state.parked_mode;
        LightLock_Unlock(&s_worker_lock);

        synth_update(rpm, throttle_pct, map_kpa, gear, speed_mph, lat_g);
        audio_stream_refill();
        media_bridge_update();
        bt_bridge_update();
        trip_logger_flush_if_needed();

        u64 sleep_ns = (bt_bridge_is_streaming() || bt_bridge_is_in_call())
                       ? 4000000ULL
                       : (parked ? 100000000ULL : 16000000ULL);
        svcSleepThread(sleep_ns);
    }
}

void worker_thread_init(void) {
    if (s_worker_running) return;
    memset(&s_shared_state, 0, sizeof(s_shared_state));
    LightLock_Init(&s_worker_lock);

    APT_SetAppCpuTimeLimit(30);
    s_worker_running = true;
    s_worker_thread = threadCreate(worker_thread_entry, NULL, 32 * 1024, 0x30, 1, false);
    if (!s_worker_thread) {
        s_worker_running = false;
    }
}

void worker_thread_cleanup(void) {
    if (!s_worker_thread) {
        s_worker_running = false;
        return;
    }
    s_worker_running = false;
    threadJoin(s_worker_thread, U64_MAX);
    threadFree(s_worker_thread);
    s_worker_thread = NULL;
}

bool worker_thread_is_running(void) {
    return (s_worker_running && s_worker_thread != NULL);
}

void worker_thread_post_synth_inputs(float rpm, float throttle_pct, float map_kpa,
                                     int current_gear, float speed_mph, float lat_g) {
    LightLock_Lock(&s_worker_lock);
    s_shared_state.rpm          = rpm;
    s_shared_state.throttle_pct = throttle_pct;
    s_shared_state.map_kpa      = map_kpa;
    s_shared_state.current_gear = current_gear;
    s_shared_state.speed_mph    = speed_mph;
    s_shared_state.lat_g        = lat_g;
    LightLock_Unlock(&s_worker_lock);
}

void worker_thread_set_parked_mode(bool parked) {
    LightLock_Lock(&s_worker_lock);
    s_shared_state.parked_mode = parked;
    LightLock_Unlock(&s_worker_lock);
}
