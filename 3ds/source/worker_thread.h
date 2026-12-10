#ifndef WORKER_THREAD_H
#define WORKER_THREAD_H

#include <3ds.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

void worker_thread_init(void);
void worker_thread_cleanup(void);
bool worker_thread_is_running(void);

void worker_thread_post_synth_inputs(float rpm, float throttle_pct, float map_kpa,
                                     int current_gear, float speed_mph, float lat_g);
void worker_thread_set_parked_mode(bool parked);

#ifdef __cplusplus
}
#endif

#endif // WORKER_THREAD_H
