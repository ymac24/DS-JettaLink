#include "layout_manager.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>

#define CONFIG_DIR  "sdmc:/3ds/jetta_telemetry"
#define CONFIG_PATH "sdmc:/3ds/jetta_telemetry/layout.cfg"

static layout_config_t s_config;

static const char* s_layout_names[LAYOUT_COUNT] = {
    "Classic Dual Dials",
    "Quad Digital Tiles",
    "Race Shift Dash",
    "Telemetry Grid"
};

void layout_reset_defaults(void) {
    memset(&s_config, 0, sizeof(s_config));
    s_config.style = LAYOUT_DUAL_DIAL;
    s_config.theme = THEME_VW_INDIGO;
    s_config.units = UNITS_IMPERIAL;
    s_config.conn_mode = CONN_MODE_ELM327_WIFI;

    s_config.slot_pids[0] = PID_ENGINE_RPM;
    s_config.slot_pids[1] = PID_VEHICLE_SPEED;
    s_config.slot_pids[2] = PID_COOLANT_TEMP;
    s_config.slot_pids[3] = PID_BATTERY_VOLTAGE_ELM;
    s_config.slot_pids[4] = PID_THROTTLE_POS;
    s_config.slot_pids[5] = PID_ENGINE_LOAD;
    s_config.slot_pids[6] = PID_INTAKE_TEMP;
    s_config.slot_pids[7] = PID_MAP_BOOST;

    strncpy(s_config.wifi_ssid, "WiFi_OBDII", sizeof(s_config.wifi_ssid) - 1);
    strncpy(s_config.target_ip, "192.168.0.10", sizeof(s_config.target_ip) - 1);
    s_config.target_port = 35000;
}

void layout_init(void) {
    layout_reset_defaults();
    if (!layout_load_from_sd()) {
        layout_save_to_sd();
    }
    theme_set(s_config.theme);
}

layout_config_t* layout_get_current(void) {
    return &s_config;
}

void layout_set_style(layout_style_id_t style) {
    if (style >= 0 && style < LAYOUT_COUNT) {
        s_config.style = style;
    }
}

void layout_cycle_style(void) {
    s_config.style = (layout_style_id_t)((s_config.style + 1) % LAYOUT_COUNT);
}

void layout_set_slot_pid(int slot, obd_pid_id_t pid) {
    if (slot >= 0 && slot < MAX_GAUGE_SLOTS && pid >= 0 && pid < PID_COUNT) {
        s_config.slot_pids[slot] = pid;
    }
}

const char* layout_get_style_name(layout_style_id_t style) {
    if (style >= 0 && style < LAYOUT_COUNT) {
        return s_layout_names[style];
    }
    return "Custom Layout";
}

bool layout_load_from_sd(void) {
    FILE* f = fopen(CONFIG_PATH, "r");
    if (!f) return false;

    char line[128];
    while (fgets(line, sizeof(line), f)) {
        char* nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';

        char key[64], val[64];
        if (sscanf(line, "%63[^=]=%63s", key, val) == 2) {
            if (strcmp(key, "style") == 0) s_config.style = (layout_style_id_t)atoi(val);
            else if (strcmp(key, "theme") == 0) s_config.theme = (dashboard_theme_id_t)atoi(val);
            else if (strcmp(key, "units") == 0) s_config.units = (units_system_t)atoi(val);
            else if (strcmp(key, "conn_mode") == 0) s_config.conn_mode = (connection_mode_t)atoi(val);
            else if (strcmp(key, "target_ip") == 0) strncpy(s_config.target_ip, val, sizeof(s_config.target_ip) - 1);
            else if (strcmp(key, "target_port") == 0) s_config.target_port = (uint16_t)atoi(val);
            else if (strncmp(key, "slot_", 5) == 0) {
                int slot_idx = atoi(key + 5);
                if (slot_idx >= 0 && slot_idx < MAX_GAUGE_SLOTS) {
                    s_config.slot_pids[slot_idx] = (obd_pid_id_t)atoi(val);
                }
            }
        }
    }
    fclose(f);
    theme_set(s_config.theme);
    return true;
}

bool layout_save_to_sd(void) {
    mkdir("sdmc:/3ds", 0777);
    mkdir(CONFIG_DIR, 0777);

    FILE* f = fopen(CONFIG_PATH, "w");
    if (!f) return false;

    fprintf(f, "# 2013 VW Jetta 3DS Telemetry Configuration\n");
    fprintf(f, "style=%d\n", s_config.style);
    fprintf(f, "theme=%d\n", s_config.theme);
    fprintf(f, "units=%d\n", s_config.units);
    fprintf(f, "conn_mode=%d\n", s_config.conn_mode);
    fprintf(f, "target_ip=%s\n", s_config.target_ip);
    fprintf(f, "target_port=%u\n", s_config.target_port);

    for (int i = 0; i < MAX_GAUGE_SLOTS; i++) {
        fprintf(f, "slot_%d=%d\n", i, s_config.slot_pids[i]);
    }

    fclose(f);
    return true;
}

bool layout_export_qr_string(char* out_buf, size_t buf_len) {
    if (!out_buf || buf_len < 100) return false;

    snprintf(out_buf, buf_len,
        "JETTA:T=%d:L=%d:U=%d:C=%d:S0=%d:S1=%d:S2=%d:S3=%d:S4=%d:S5=%d:S6=%d:S7=%d",
        s_config.theme,
        s_config.style,
        s_config.units,
        s_config.conn_mode,
        s_config.slot_pids[0],
        s_config.slot_pids[1],
        s_config.slot_pids[2],
        s_config.slot_pids[3],
        s_config.slot_pids[4],
        s_config.slot_pids[5],
        s_config.slot_pids[6],
        s_config.slot_pids[7]
    );
    return true;
}

bool layout_import_qr_string(const char* in_str) {
    if (!in_str || strncmp(in_str, "JETTA:", 6) != 0) return false;

    int t, l, u, c, s[MAX_GAUGE_SLOTS];
    int parsed = sscanf(in_str,
        "JETTA:T=%d:L=%d:U=%d:C=%d:S0=%d:S1=%d:S2=%d:S3=%d:S4=%d:S5=%d:S6=%d:S7=%d",
        &t, &l, &u, &c,
        &s[0], &s[1], &s[2], &s[3], &s[4], &s[5], &s[6], &s[7]
    );

    if (parsed == 12) {
        s_config.theme = (dashboard_theme_id_t)t;
        s_config.style = (layout_style_id_t)l;
        s_config.units = (units_system_t)u;
        s_config.conn_mode = (connection_mode_t)c;
        for (int i = 0; i < MAX_GAUGE_SLOTS; i++) {
            s_config.slot_pids[i] = (obd_pid_id_t)s[i];
        }
        theme_set(s_config.theme);
        layout_save_to_sd();
        return true;
    }
    return false;
}
