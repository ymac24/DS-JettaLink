#include "maintenance.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

maintenance_state_t g_maintenance;

#define DEFAULT_SERVICE_FILE "sdmc:/3ds/jetta_telemetry_pro_v3_15/service.cfg"
#define DEFAULT_LOG_FILE     "sdmc:/3ds/jetta_telemetry_pro_v3_15/service_history.log"

void maintenance_init(void) {
    memset(&g_maintenance, 0, sizeof(maintenance_state_t));
    g_maintenance.current_odometer = 115000; // Realistic starting odometer for 2013 Jetta

    // 1. Engine Oil & Filter
    g_maintenance.items[SERVICE_ENGINE_OIL].id = SERVICE_ENGINE_OIL;
    strncpy(g_maintenance.items[SERVICE_ENGINE_OIL].name, "Engine Oil & Filter", 31);
    strncpy(g_maintenance.items[SERVICE_ENGINE_OIL].spec, "VW 502.00 5W-40 (6.0 qt)", 31);
    g_maintenance.items[SERVICE_ENGINE_OIL].interval_miles = 5000;
    g_maintenance.items[SERVICE_ENGINE_OIL].last_service_miles = 112500;

    // 2. 09G Automatic Transmission Fluid (ATF)
    g_maintenance.items[SERVICE_09G_ATF].id = SERVICE_09G_ATF;
    strncpy(g_maintenance.items[SERVICE_09G_ATF].name, "09G ATF & Filter", 31);
    strncpy(g_maintenance.items[SERVICE_09G_ATF].spec, "Aisin JWS 3309 / G 055 025", 31);
    g_maintenance.items[SERVICE_09G_ATF].interval_miles = 50000;
    g_maintenance.items[SERVICE_09G_ATF].last_service_miles = 100000;

    // 3. Spark Plugs
    g_maintenance.items[SERVICE_SPARK_PLUGS].id = SERVICE_SPARK_PLUGS;
    strncpy(g_maintenance.items[SERVICE_SPARK_PLUGS].name, "5x Spark Plugs", 31);
    strncpy(g_maintenance.items[SERVICE_SPARK_PLUGS].spec, "NGK PZFR5Q-11 (0.043 in)", 31);
    g_maintenance.items[SERVICE_SPARK_PLUGS].interval_miles = 40000;
    g_maintenance.items[SERVICE_SPARK_PLUGS].last_service_miles = 80000;

    // 4. Brake Fluid Flush
    g_maintenance.items[SERVICE_BRAKE_FLUID].id = SERVICE_BRAKE_FLUID;
    strncpy(g_maintenance.items[SERVICE_BRAKE_FLUID].name, "Brake Fluid Flush", 31);
    strncpy(g_maintenance.items[SERVICE_BRAKE_FLUID].spec, "DOT 4 High Performance", 31);
    g_maintenance.items[SERVICE_BRAKE_FLUID].interval_miles = 30000;
    g_maintenance.items[SERVICE_BRAKE_FLUID].last_service_miles = 105000;

    // 5. Engine & Cabin Air Filters
    g_maintenance.items[SERVICE_AIR_FILTERS].id = SERVICE_AIR_FILTERS;
    strncpy(g_maintenance.items[SERVICE_AIR_FILTERS].name, "Air & Cabin Filters", 31);
    strncpy(g_maintenance.items[SERVICE_AIR_FILTERS].spec, "OEM 1K0129620D / Activated C", 31);
    g_maintenance.items[SERVICE_AIR_FILTERS].interval_miles = 20000;
    g_maintenance.items[SERVICE_AIR_FILTERS].last_service_miles = 100000;

    // 6. Tire Rotation & Balance
    g_maintenance.items[SERVICE_TIRE_ROTATION].id = SERVICE_TIRE_ROTATION;
    strncpy(g_maintenance.items[SERVICE_TIRE_ROTATION].name, "Tire Rotation & PSI", 31);
    strncpy(g_maintenance.items[SERVICE_TIRE_ROTATION].spec, "Front-to-Rear Cross (34 PSI)", 31);
    g_maintenance.items[SERVICE_TIRE_ROTATION].interval_miles = 5000;
    g_maintenance.items[SERVICE_TIRE_ROTATION].last_service_miles = 112000;

    // Load saved state if present
    maintenance_load_config(DEFAULT_SERVICE_FILE);
    maintenance_update_odometer(g_maintenance.current_odometer);
}

void maintenance_cleanup(void) {
    maintenance_save_config(DEFAULT_SERVICE_FILE);
}

void maintenance_update_odometer(uint32_t odo_miles) {
    g_maintenance.current_odometer = odo_miles;

    for (int i = 0; i < SERVICE_ITEM_COUNT; i++) {
        uint32_t next_due = g_maintenance.items[i].last_service_miles + g_maintenance.items[i].interval_miles;
        g_maintenance.items[i].miles_remaining = (int32_t)next_due - (int32_t)odo_miles;
        g_maintenance.items[i].overdue = (g_maintenance.items[i].miles_remaining <= 0);
        g_maintenance.items[i].warning = (g_maintenance.items[i].miles_remaining <= 1000 && !g_maintenance.items[i].overdue);
    }
}

void maintenance_reset_service(service_item_id_t item_id) {
    if (item_id < 0 || item_id >= SERVICE_ITEM_COUNT) return;

    g_maintenance.items[item_id].last_service_miles = g_maintenance.current_odometer;
    maintenance_update_odometer(g_maintenance.current_odometer);

    snprintf(g_maintenance.last_reset_message, sizeof(g_maintenance.last_reset_message),
             "Reset %s at %lu mi", g_maintenance.items[item_id].name, (unsigned long)g_maintenance.current_odometer);

    // Append to service history log on SD card
    FILE* log_f = fopen(DEFAULT_LOG_FILE, "a");
    if (log_f) {
        fprintf(log_f, "SERVICE RESET: %s | ODO: %lu mi | Spec: %s\n",
                g_maintenance.items[item_id].name,
                (unsigned long)g_maintenance.current_odometer,
                g_maintenance.items[item_id].spec);
        fclose(log_f);
    }

    maintenance_save_config(DEFAULT_SERVICE_FILE);
}

const service_item_t* maintenance_get_item(service_item_id_t item_id) {
    if (item_id < 0 || item_id >= SERVICE_ITEM_COUNT) return NULL;
    return &g_maintenance.items[item_id];
}

const maintenance_state_t* maintenance_get_state(void) {
    return &g_maintenance;
}

void maintenance_save_config(const char* filepath) {
    FILE* f = fopen(filepath, "w");
    if (!f) return;

    fprintf(f, "# Jetta 3DS Telemetry Pro V2.4 - Maintenance State\n");
    fprintf(f, "odometer=%lu\n", (unsigned long)g_maintenance.current_odometer);

    for (int i = 0; i < SERVICE_ITEM_COUNT; i++) {
        fprintf(f, "item_%d_last=%lu\n", i, (unsigned long)g_maintenance.items[i].last_service_miles);
        fprintf(f, "item_%d_interval=%lu\n", i, (unsigned long)g_maintenance.items[i].interval_miles);
    }

    fclose(f);
}

void maintenance_load_config(const char* filepath) {
    FILE* f = fopen(filepath, "r");
    if (!f) return;

    char line[128];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n') continue;

        unsigned long val = 0;
        int idx = 0;
        if (sscanf(line, "odometer=%lu", &val) == 1) {
            g_maintenance.current_odometer = val;
        } else if (sscanf(line, "item_%d_last=%lu", &idx, &val) == 2 && idx < SERVICE_ITEM_COUNT) {
            g_maintenance.items[idx].last_service_miles = val;
        } else if (sscanf(line, "item_%d_interval=%lu", &idx, &val) == 2 && idx < SERVICE_ITEM_COUNT) {
            g_maintenance.items[idx].interval_miles = val;
        }
    }

    fclose(f);
}
