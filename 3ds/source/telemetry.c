#include "telemetry.h"
#include "layout_manager.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <malloc.h>

#define SOC_ALIGN       0x1000
#define SOC_BUFFERSIZE  0x100000

vehicle_telemetry_t g_telemetry;

static u32* s_soc_buffer = NULL;
static int  s_socket_fd = -1;
static bool s_soc_initialized = false;

static const char* s_gear_names[] = {
    "P", "R", "N", "D", "S", "M1", "M2", "M3", "M4", "M5", "M6"
};

const char* telemetry_get_gear_string(vag_gear_t gear) {
    if (gear >= 0 && gear <= GEAR_M6) return s_gear_names[gear];
    return "-";
}

static const pid_metadata_t s_pid_metadata[PID_COUNT] = {
    [PID_NONE] = { PID_NONE, "", "---", "None", "", "", 0, 100, 80, 95 },
    [PID_ENGINE_RPM] = { PID_ENGINE_RPM, "010C", "RPM", "Engine Speed", "RPM", "RPM", 0, 7000, 5800, 6200 },
    [PID_VEHICLE_SPEED] = { PID_VEHICLE_SPEED, "010D", "SPD", "Vehicle Speed", "km/h", "MPH", 0, 160, 85, 120 },
    [PID_COOLANT_TEMP] = { PID_COOLANT_TEMP, "0105", "ECT", "Coolant Temp", "°C", "°F", 0, 260, 225, 245 },
    [PID_INTAKE_TEMP] = { PID_INTAKE_TEMP, "010F", "IAT", "Intake Air Temp", "°C", "°F", -20, 180, 140, 160 },
    [PID_THROTTLE_POS] = { PID_THROTTLE_POS, "0111", "TPS", "Throttle Pos", "%", "%", 0, 100, 85, 95 },
    [PID_ENGINE_LOAD] = { PID_ENGINE_LOAD, "0104", "LOD", "Engine Load", "%", "%", 0, 100, 85, 95 },
    [PID_MAP_BOOST] = { PID_MAP_BOOST, "010B", "MAP", "Manifold / Boost", "kPa", "PSI", 0, 35, 20, 25 },
    [PID_MAF_AIR_FLOW] = { PID_MAF_AIR_FLOW, "0110", "MAF", "Mass Air Flow", "g/s", "g/s", 0, 250, 180, 220 },
    [PID_SHORT_FUEL_TRIM] = { PID_SHORT_FUEL_TRIM, "0106", "STFT", "Short Fuel Trim", "%", "%", -25, 25, 15, 20 },
    [PID_LONG_FUEL_TRIM] = { PID_LONG_FUEL_TRIM, "0107", "LTFT", "Long Fuel Trim", "%", "%", -25, 25, 12, 18 },
    [PID_TIMING_ADVANCE] = { PID_TIMING_ADVANCE, "010E", "ADV", "Timing Advance", "°", "°", -20, 50, 35, 45 },
    [PID_FUEL_LEVEL] = { PID_FUEL_LEVEL, "012F", "FUEL", "Fuel Tank Level", "%", "%", 0, 100, 15, 10 },
    [PID_BAROMETRIC_PRESSURE] = { PID_BAROMETRIC_PRESSURE, "0133", "BARO", "Barometric Pres", "kPa", "PSI", 50, 110, 80, 90 },
    [PID_CATALYST_TEMP] = { PID_CATALYST_TEMP, "013C", "CAT", "Catalyst Temp", "°C", "°F", 200, 1800, 1500, 1650 },
    [PID_ECU_VOLTAGE] = { PID_ECU_VOLTAGE, "0142", "ECUV", "ECU Voltage", "V", "V", 9, 16, 11.8f, 15.2f },
    [PID_AMBIENT_TEMP] = { PID_AMBIENT_TEMP, "0146", "AAT", "Ambient Temp", "°C", "°F", -20, 130, 105, 115 },
    [PID_OIL_TEMP] = { PID_OIL_TEMP, "015C", "OIL", "Engine Oil Temp", "°C", "°F", 50, 280, 245, 260 },
    [PID_ENGINE_RUN_TIME] = { PID_ENGINE_RUN_TIME, "011F", "TIME", "Run Time", "s", "s", 0, 36000, 30000, 35000 },
    [PID_DISTANCE_MIL] = { PID_DISTANCE_MIL, "0121", "MIL_D", "Dist With CEL", "km", "mi", 0, 10000, 50, 100 },
    [PID_BATTERY_VOLTAGE_ELM] = { PID_BATTERY_VOLTAGE_ELM, "ATRV", "BATT", "Battery Voltage", "V", "V", 9, 16, 11.8f, 15.2f },

    // Transmission
    [PID_CURRENT_GEAR] = { PID_CURRENT_GEAR, "GEAR", "GEAR", "Current Gear", "", "", 0, 10, 0, 0 },
    [PID_TARGET_GEAR] = { PID_TARGET_GEAR, "TGEAR", "T-GEAR", "Target Gear", "", "", 0, 10, 0, 0 },
    [PID_ATF_TEMP] = { PID_ATF_TEMP, "ATFT", "ATF", "Trans Fluid Temp", "°C", "°F", 0, 260, 215, 235 },
    [PID_TCC_SLIP_RPM] = { PID_TCC_SLIP_RPM, "TCC_S", "TCC-SLIP", "Torque Conv Slip", "RPM", "RPM", -500, 2500, 1000, 1500 },
    [PID_TCC_LOCKUP_STATE] = { PID_TCC_LOCKUP_STATE, "TCC", "TCC", "TCC Lockup State", "", "", 0, 2, 0, 0 },

    // Chassis & Dynamics
    [PID_WHEEL_SPEED_FL] = { PID_WHEEL_SPEED_FL, "W_FL", "FL-SPD", "Front Left Speed", "km/h", "MPH", 0, 160, 85, 120 },
    [PID_WHEEL_SPEED_FR] = { PID_WHEEL_SPEED_FR, "W_FR", "FR-SPD", "Front Right Speed", "km/h", "MPH", 0, 160, 85, 120 },
    [PID_WHEEL_SPEED_RL] = { PID_WHEEL_SPEED_RL, "W_RL", "RL-SPD", "Rear Left Speed", "km/h", "MPH", 0, 160, 85, 120 },
    [PID_WHEEL_SPEED_RR] = { PID_WHEEL_SPEED_RR, "W_RR", "RR-SPD", "Rear Right Speed", "km/h", "MPH", 0, 160, 85, 120 },
    [PID_STEERING_ANGLE] = { PID_STEERING_ANGLE, "SAS", "STEER", "Steering Angle", "°", "°", -540, 540, 360, 480 },
    [PID_BRAKE_PRESSURE] = { PID_BRAKE_PRESSURE, "BRK_P", "BRAKE", "Brake Line Pres", "Bar", "PSI", 0, 150, 100, 130 },
    [PID_G_FORCE_LAT] = { PID_G_FORCE_LAT, "G_LAT", "LAT-G", "Lateral G-Force", "g", "g", -1.5f, 1.5f, 0.8f, 1.1f },
    [PID_G_FORCE_LON] = { PID_G_FORCE_LON, "G_LON", "LON-G", "Longitudinal G", "g", "g", -1.5f, 1.5f, 0.7f, 1.0f },
    [PID_YAW_RATE] = { PID_YAW_RATE, "YAW", "YAW", "Yaw Rotation Rate", "°/s", "°/s", -100, 100, 50, 80 },
    [PID_ESP_INTERVENTION] = { PID_ESP_INTERVENTION, "ESP", "ESP", "Traction / ESP", "", "", 0, 1, 0, 1 },

    // 2.5L 07K Engine
    [PID_CYL1_KNOCK] = { PID_CYL1_KNOCK, "KNK1", "KNK-1", "Cyl 1 Knock Retard", "°", "°", 0, 15, 3.0f, 6.0f },
    [PID_CYL2_KNOCK] = { PID_CYL2_KNOCK, "KNK2", "KNK-2", "Cyl 2 Knock Retard", "°", "°", 0, 15, 3.0f, 6.0f },
    [PID_CYL3_KNOCK] = { PID_CYL3_KNOCK, "KNK3", "KNK-3", "Cyl 3 Knock Retard", "°", "°", 0, 15, 3.0f, 6.0f },
    [PID_CYL4_KNOCK] = { PID_CYL4_KNOCK, "KNK4", "KNK-4", "Cyl 4 Knock Retard", "°", "°", 0, 15, 3.0f, 6.0f },
    [PID_CYL5_KNOCK] = { PID_CYL5_KNOCK, "KNK5", "KNK-5", "Cyl 5 Knock Retard", "°", "°", 0, 15, 3.0f, 6.0f },
    [PID_CYL1_MISFIRE] = { PID_CYL1_MISFIRE, "MIS1", "MIS-1", "Cyl 1 Misfires", "", "", 0, 100, 5, 20 },
    [PID_CYL2_MISFIRE] = { PID_CYL2_MISFIRE, "MIS2", "MIS-2", "Cyl 2 Misfires", "", "", 0, 100, 5, 20 },
    [PID_CYL3_MISFIRE] = { PID_CYL3_MISFIRE, "MIS3", "MIS-3", "Cyl 3 Misfires", "", "", 0, 100, 5, 20 },
    [PID_CYL4_MISFIRE] = { PID_CYL4_MISFIRE, "MIS4", "MIS-4", "Cyl 4 Misfires", "", "", 0, 100, 5, 20 },
    [PID_CYL5_MISFIRE] = { PID_CYL5_MISFIRE, "MIS5", "MIS-5", "Cyl 5 Misfires", "", "", 0, 100, 5, 20 },
    [PID_CALCULATED_TORQUE] = { PID_CALCULATED_TORQUE, "TRQ", "TORQUE", "Engine Crank Torque", "Nm", "lb-ft", 0, 300, 220, 250 },
    [PID_LAMBDA_AFR] = { PID_LAMBDA_AFR, "AFR", "AFR", "Air-Fuel Ratio", ":1", ":1", 10.0f, 20.0f, 15.5f, 16.5f },
    [PID_VVT_CAM_ANGLE] = { PID_VVT_CAM_ANGLE, "VVT", "VVT", "Intake Cam Advance", "°", "°", 0, 50, 40, 45 },

    // Body & Comfort
    [PID_DOOR_STATUS_MASK] = { PID_DOOR_STATUS_MASK, "DOOR", "DOORS", "Door Status Mask", "", "", 0, 63, 0, 0 },
    [PID_LIGHTS_MASK] = { PID_LIGHTS_MASK, "LGHT", "LIGHTS", "Lights Status Mask", "", "", 0, 63, 0, 0 },
    [PID_SEATBELT_MASK] = { PID_SEATBELT_MASK, "BELT", "BELTS", "Seatbelt Mask", "", "", 0, 3, 0, 0 },
    [PID_FUEL_LITERS] = { PID_FUEL_LITERS, "F_VOL", "FUEL-VOL", "Fuel Volume", "L", "gal", 0, 55, 8, 4 },

    // Climate & HVAC
    [PID_AC_PRESSURE] = { PID_AC_PRESSURE, "AC_P", "AC-PRES", "A/C Line Pressure", "Bar", "PSI", 0, 30, 24, 28 },
    [PID_AC_TORQUE_LOAD] = { PID_AC_TORQUE_LOAD, "AC_T", "AC-LOAD", "A/C Torque Drag", "Nm", "lb-ft", 0, 20, 12, 16 },
    [PID_EVAP_TEMP] = { PID_EVAP_TEMP, "EVAP", "EVAP-T", "Evaporator Temp", "°C", "°F", -5, 30, 18, 25 },

    // Satellite GPS Navigation Metrics
    [PID_GPS_LATITUDE] = { PID_GPS_LATITUDE, "LAT", "LAT", "GPS Latitude", "°", "°", -90, 90, 0, 0 },
    [PID_GPS_LONGITUDE] = { PID_GPS_LONGITUDE, "LON", "LON", "GPS Longitude", "°", "°", -180, 180, 0, 0 },
    [PID_GPS_HEADING] = { PID_GPS_HEADING, "HEAD", "HEADING", "Compass Heading", "°", "°", 0, 360, 0, 0 },
    [PID_GPS_SPEED] = { PID_GPS_SPEED, "GSPD", "GPS-SPD", "GPS Ground Speed", "km/h", "MPH", 0, 160, 85, 120 },
    [PID_GPS_ALTITUDE] = { PID_GPS_ALTITUDE, "ALT", "ALT", "Elevation Altitude", "m", "ft", -100, 5000, 0, 0 },
    [PID_GPS_SATELLITES] = { PID_GPS_SATELLITES, "SATS", "SATS", "Satellites Locked", "", "", 0, 24, 0, 0 },
    [PID_GPS_FIX_STATUS] = { PID_GPS_FIX_STATUS, "FIX", "FIX", "GPS Fix Status", "", "", 0, 1, 0, 0 }
};

const pid_metadata_t* telemetry_get_metadata(obd_pid_id_t pid) {
    if (pid >= 0 && pid < PID_COUNT) return &s_pid_metadata[pid];
    return &s_pid_metadata[PID_NONE];
}

float telemetry_get_value(obd_pid_id_t pid, units_system_t units) {
    if (pid < 0 || pid >= PID_COUNT) return 0.0f;
    float val = g_telemetry.values[pid];

    if (units == UNITS_IMPERIAL) {
        switch (pid) {
            case PID_VEHICLE_SPEED:
            case PID_WHEEL_SPEED_FL:
            case PID_WHEEL_SPEED_FR:
            case PID_WHEEL_SPEED_RL:
            case PID_WHEEL_SPEED_RR:
            case PID_GPS_SPEED:
                return val * 0.621371f; // km/h -> MPH
            case PID_COOLANT_TEMP:
            case PID_INTAKE_TEMP:
            case PID_CATALYST_TEMP:
            case PID_AMBIENT_TEMP:
            case PID_OIL_TEMP:
            case PID_ATF_TEMP:
            case PID_EVAP_TEMP:
                return (val * 1.8f) + 32.0f; // °C -> °F
            case PID_MAP_BOOST: {
                float baro = g_telemetry.values[PID_BAROMETRIC_PRESSURE];
                if (baro < 50.0f) baro = 101.3f;
                float boost = (val - baro) * 0.145038f;
                return (boost > 0.0f) ? boost : 0.0f;
            }
            case PID_BRAKE_PRESSURE:
            case PID_AC_PRESSURE:
                return val * 14.5038f; // Bar -> PSI
            case PID_CALCULATED_TORQUE:
            case PID_AC_TORQUE_LOAD:
                return val * 0.737562f; // Nm -> lb-ft
            case PID_FUEL_LITERS:
                return val * 0.264172f; // L -> gal
            case PID_GPS_ALTITUDE:
                return val * 3.28084f; // Meters -> Feet
            case PID_DISTANCE_MIL:
                return val * 0.621371f;
            default:
                break;
        }
    }
    return val;
}

const char* telemetry_get_unit(obd_pid_id_t pid, units_system_t units) {
    const pid_metadata_t* meta = telemetry_get_metadata(pid);
    return (units == UNITS_IMPERIAL) ? meta->unit_imperial : meta->unit_metric;
}

void telemetry_reset_peaks(void) {
    g_telemetry.peak_rpm = 0.0f;
    g_telemetry.peak_speed = 0.0f;
    g_telemetry.peak_coolant = 0.0f;
    g_telemetry.peak_load = 0.0f;
    g_telemetry.peak_lat_g = 0.0f;
    g_telemetry.peak_torque = 0.0f;
}

static void update_peaks(void) {
    if (g_telemetry.values[PID_ENGINE_RPM] > g_telemetry.peak_rpm)
        g_telemetry.peak_rpm = g_telemetry.values[PID_ENGINE_RPM];
    if (g_telemetry.values[PID_VEHICLE_SPEED] > g_telemetry.peak_speed)
        g_telemetry.peak_speed = g_telemetry.values[PID_VEHICLE_SPEED];
    if (g_telemetry.values[PID_COOLANT_TEMP] > g_telemetry.peak_coolant)
        g_telemetry.peak_coolant = g_telemetry.values[PID_COOLANT_TEMP];
    if (g_telemetry.values[PID_ENGINE_LOAD] > g_telemetry.peak_load)
        g_telemetry.peak_load = g_telemetry.values[PID_ENGINE_LOAD];
    if (fabsf(g_telemetry.values[PID_G_FORCE_LAT]) > g_telemetry.peak_lat_g)
        g_telemetry.peak_lat_g = fabsf(g_telemetry.values[PID_G_FORCE_LAT]);
    if (g_telemetry.values[PID_CALCULATED_TORQUE] > g_telemetry.peak_torque)
        g_telemetry.peak_torque = g_telemetry.values[PID_CALCULATED_TORQUE];

    g_telemetry.g_trail_x[g_telemetry.g_trail_head] = g_telemetry.values[PID_G_FORCE_LAT];
    g_telemetry.g_trail_y[g_telemetry.g_trail_head] = g_telemetry.values[PID_G_FORCE_LON];
    g_telemetry.g_trail_head = (g_telemetry.g_trail_head + 1) % G_TRAIL_LENGTH;
}

void telemetry_init(void) {
    memset(&g_telemetry, 0, sizeof(g_telemetry));
    g_telemetry.conn_status = CONN_DISCONNECTED;
    snprintf(g_telemetry.status_message, sizeof(g_telemetry.status_message), "Initializing Pro V2.0 Network...");

    s_soc_buffer = (u32*)memalign(SOC_ALIGN, SOC_BUFFERSIZE);
    if (s_soc_buffer) {
        Result ret = socInit(s_soc_buffer, SOC_BUFFERSIZE);
        if (R_SUCCEEDED(ret)) {
            s_soc_initialized = true;
            snprintf(g_telemetry.status_message, sizeof(g_telemetry.status_message), "SOC Ready. Listening for ESP32 CAN+GPS.");
        }
    }

    layout_config_t* cfg = layout_get_current();
    telemetry_set_mode(cfg->conn_mode, cfg->target_ip, cfg->target_port);
}

void telemetry_cleanup(void) {
    if (s_socket_fd >= 0) {
        close(s_socket_fd);
        s_socket_fd = -1;
    }
    if (s_soc_initialized) {
        socExit();
        s_soc_initialized = false;
    }
    if (s_soc_buffer) {
        free(s_soc_buffer);
        s_soc_buffer = NULL;
    }
}

void telemetry_set_mode(connection_mode_t mode, const char* ip, uint16_t port) {
    if (s_socket_fd >= 0) {
        close(s_socket_fd);
        s_socket_fd = -1;
    }

    g_telemetry.conn_mode = mode;
    if (ip) strncpy(g_telemetry.target_ip, ip, sizeof(g_telemetry.target_ip) - 1);
    g_telemetry.target_port = port;
    g_telemetry.conn_status = CONN_DISCONNECTED;
}

static void update_esp32_mode(void) {
    if (s_socket_fd < 0) {
        s_socket_fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s_socket_fd < 0) return;

        int flags = fcntl(s_socket_fd, F_GETFL, 0);
        fcntl(s_socket_fd, F_SETFL, flags | O_NONBLOCK);

        struct sockaddr_in bind_addr;
        memset(&bind_addr, 0, sizeof(bind_addr));
        bind_addr.sin_family = AF_INET;
        bind_addr.sin_port = htons(g_telemetry.target_port ? g_telemetry.target_port : 35555);
        bind_addr.sin_addr.s_addr = htonl(INADDR_ANY);

        if (bind(s_socket_fd, (struct sockaddr*)&bind_addr, sizeof(bind_addr)) < 0) {
            close(s_socket_fd);
            s_socket_fd = -1;
            return;
        }

        g_telemetry.conn_status = CONN_CONNECTING;
        snprintf(g_telemetry.status_message, sizeof(g_telemetry.status_message), "Listening on :%u",
                 ntohs(bind_addr.sin_port));
    }

    esp32_telemetry_packet_t pkt;
    struct sockaddr_in sender;
    socklen_t sender_len = sizeof(sender);

    ssize_t len = recvfrom(s_socket_fd, &pkt, sizeof(pkt), 0, (struct sockaddr*)&sender, &sender_len);
    if (len == sizeof(esp32_telemetry_packet_t) && (pkt.magic == 0x56574342 || pkt.magic == 0x56574333)) { // 'VWCB' or 'VWC3' Pro V2.3
        g_telemetry.conn_status = CONN_CONNECTED;
        snprintf(g_telemetry.status_message, sizeof(g_telemetry.status_message), "ESP32 CAN+GPS Live (50Hz)");

        // Engine
        g_telemetry.values[PID_ENGINE_RPM]          = (float)pkt.rpm / 4.0f;
        g_telemetry.values[PID_VEHICLE_SPEED]       = (float)pkt.speed_kmh;
        g_telemetry.values[PID_COOLANT_TEMP]        = (float)pkt.coolant_c;
        g_telemetry.values[PID_INTAKE_TEMP]         = (float)pkt.intake_c;
        g_telemetry.values[PID_THROTTLE_POS]        = (float)pkt.throttle_pct;
        g_telemetry.values[PID_ENGINE_LOAD]         = (float)pkt.engine_load_pct;
        g_telemetry.values[PID_MAP_BOOST]           = (float)pkt.map_kpa;
        g_telemetry.values[PID_MAF_AIR_FLOW]        = (float)pkt.maf_gps / 100.0f;
        g_telemetry.values[PID_SHORT_FUEL_TRIM]     = (float)pkt.stft_pct / 100.0f;
        g_telemetry.values[PID_LONG_FUEL_TRIM]      = (float)pkt.ltft_pct / 100.0f;
        g_telemetry.values[PID_TIMING_ADVANCE]      = (float)pkt.timing_deg;
        g_telemetry.values[PID_FUEL_LEVEL]          = (float)pkt.fuel_level_pct;
        g_telemetry.values[PID_ECU_VOLTAGE]         = (float)pkt.ecu_mv / 1000.0f;
        g_telemetry.values[PID_BATTERY_VOLTAGE_ELM] = (float)pkt.ecu_mv / 1000.0f;

        // 09G Transmission
        g_telemetry.values[PID_CURRENT_GEAR]        = (float)pkt.current_gear;
        g_telemetry.values[PID_TARGET_GEAR]         = (float)pkt.target_gear;
        g_telemetry.values[PID_ATF_TEMP]            = (float)pkt.atf_temp_c;
        g_telemetry.values[PID_TCC_SLIP_RPM]        = (float)pkt.tcc_slip_rpm;
        g_telemetry.values[PID_TCC_LOCKUP_STATE]    = (float)pkt.tcc_state;

        // Chassis & Dynamics
        g_telemetry.values[PID_WHEEL_SPEED_FL]      = (float)pkt.wheel_speed_fl / 100.0f;
        g_telemetry.values[PID_WHEEL_SPEED_FR]      = (float)pkt.wheel_speed_fr / 100.0f;
        g_telemetry.values[PID_WHEEL_SPEED_RL]      = (float)pkt.wheel_speed_rl / 100.0f;
        g_telemetry.values[PID_WHEEL_SPEED_RR]      = (float)pkt.wheel_speed_rr / 100.0f;
        g_telemetry.values[PID_STEERING_ANGLE]      = (float)pkt.steering_angle_deg;
        g_telemetry.values[PID_BRAKE_PRESSURE]      = (float)pkt.brake_pressure_bar / 10.0f;
        g_telemetry.values[PID_G_FORCE_LAT]         = (float)pkt.lat_g_milli / 1000.0f;
        g_telemetry.values[PID_G_FORCE_LON]         = (float)pkt.lon_g_milli / 1000.0f;
        g_telemetry.values[PID_YAW_RATE]            = (float)pkt.yaw_rate_deg_s / 10.0f;
        g_telemetry.values[PID_ESP_INTERVENTION]    = (pkt.flags & 0x02) ? 1.0f : 0.0f;

        // 2.5L 07K Knock & Misfires
        for (int i = 0; i < 5; i++) {
            g_telemetry.values[PID_CYL1_KNOCK + i]   = (float)pkt.cyl_knock[i] / 2.0f;
            g_telemetry.values[PID_CYL1_MISFIRE + i] = (float)pkt.cyl_misfire[i];
        }
        g_telemetry.values[PID_CALCULATED_TORQUE]   = (float)pkt.engine_torque_nm;
        g_telemetry.values[PID_LAMBDA_AFR]          = (float)pkt.lambda_afr_milli / 100.0f;
        g_telemetry.values[PID_VVT_CAM_ANGLE]       = (float)pkt.vvt_cam_angle;
        g_telemetry.values[PID_OIL_TEMP]            = (float)pkt.oil_temp_c;

        // Body & HVAC
        g_telemetry.values[PID_DOOR_STATUS_MASK]    = (float)pkt.doors_mask;
        g_telemetry.values[PID_LIGHTS_MASK]         = (float)pkt.lights_mask;
        g_telemetry.values[PID_FUEL_LITERS]         = (float)pkt.fuel_liters;
        g_telemetry.values[PID_AC_PRESSURE]         = (float)pkt.ac_pressure_bar;
        g_telemetry.values[PID_AC_TORQUE_LOAD]      = (float)pkt.ac_torque_nm;
        g_telemetry.values[PID_EVAP_TEMP]           = (float)pkt.evap_temp_c;

        // Live Satellite GPS Navigation
        g_telemetry.values[PID_GPS_LATITUDE]        = (float)pkt.gps_lat_e7 / 10000000.0f;
        g_telemetry.values[PID_GPS_LONGITUDE]       = (float)pkt.gps_lon_e7 / 10000000.0f;
        g_telemetry.values[PID_GPS_HEADING]         = (float)pkt.gps_heading_deg / 10.0f;
        g_telemetry.values[PID_GPS_SPEED]           = ((float)pkt.gps_speed_cms / 100.0f) * 3.6f; // cm/s -> km/h
        g_telemetry.values[PID_GPS_ALTITUDE]        = (float)pkt.gps_alt_m;
        g_telemetry.values[PID_GPS_SATELLITES]      = (float)pkt.gps_satellites;
        g_telemetry.values[PID_GPS_FIX_STATUS]      = (float)pkt.gps_fix;

        g_telemetry.cel_active = (pkt.flags & 0x01) != 0;
        g_telemetry.dtc_count  = pkt.dtc_count;
        g_telemetry.packets_received++;
        update_peaks();
    }
}

void telemetry_update(void) {
    if (!s_soc_initialized) return;
    update_esp32_mode();
}

void telemetry_request_dtcs(void) {
}

void telemetry_clear_dtcs(void) {
    g_telemetry.dtc_count = 0;
    g_telemetry.cel_active = false;
}
