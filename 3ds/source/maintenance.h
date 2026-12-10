#ifndef MAINTENANCE_H
#define MAINTENANCE_H

#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SERVICE_ENGINE_OIL = 0,
    SERVICE_09G_ATF = 1,
    SERVICE_SPARK_PLUGS = 2,
    SERVICE_BRAKE_FLUID = 3,
    SERVICE_AIR_FILTERS = 4,
    SERVICE_TIRE_ROTATION = 5,
    SERVICE_ITEM_COUNT = 6
} service_item_id_t;

typedef struct {
    service_item_id_t id;
    char name[32];
    char spec[32];               // E.g. "VW 502.00 5W-40", "Aisin JWS 3309"
    uint32_t interval_miles;     // E.g. 5000, 50000, 40000
    uint32_t last_service_miles; // Odometer at last service
    int32_t  miles_remaining;    // Can be negative if overdue
    bool     overdue;
    bool     warning;            // Under 1000 miles remaining
} service_item_t;

typedef struct {
    uint32_t current_odometer;   // Current vehicle odometer
    service_item_t items[SERVICE_ITEM_COUNT];
    char last_reset_message[64];
    uint32_t last_reset_time;
} maintenance_state_t;

void maintenance_init(void);
void maintenance_cleanup(void);
void maintenance_update_odometer(uint32_t odo_miles);
void maintenance_reset_service(service_item_id_t item_id);
void maintenance_save_config(const char* filepath);
void maintenance_load_config(const char* filepath);

const service_item_t* maintenance_get_item(service_item_id_t item_id);
const maintenance_state_t* maintenance_get_state(void);

extern maintenance_state_t g_maintenance;

#ifdef __cplusplus
}
#endif

#endif // MAINTENANCE_H
