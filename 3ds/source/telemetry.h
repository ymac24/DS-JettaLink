#ifndef TELEMETRY_H
#define TELEMETRY_H

#include <3ds.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Maximum number of active gauge slots in any layout
#define MAX_GAUGE_SLOTS 8
#define MAX_DTC_CODES   16

// Connection Modes
typedef enum {
    CONN_MODE_ELM327_WIFI = 0, // Option A: Direct ELM327 Wi-Fi adapter (TCP socket 192.168.0.10:35000)
    CONN_MODE_ESP32_BRIDGE = 1 // Option B: High-speed ESP32 CAN Bridge (UDP broadcast 50Hz)
} connection_mode_t;

// Connection Status
typedef enum {
    CONN_DISCONNECTED = 0,
    CONN_CONNECTING,
    CONN_INITIALIZING,
    CONN_CONNECTED,
    CONN_ERROR
} connection_status_t;

// Measurement Units
typedef enum {
    UNITS_IMPERIAL = 0, // MPH, deg F, PSI, MPG
    UNITS_METRIC   = 1  // km/h, deg C, kPa, L/100km
} units_system_t;

// Standard OBD-II PIDs and Extended VW Telemetry IDs
typedef enum {
    PID_NONE = 0,
    PID_ENGINE_RPM,                 // 010C: Engine Speed (RPM)
    PID_VEHICLE_SPEED,              // 010D: Speed (km/h or MPH)
    PID_COOLANT_TEMP,               // 0105: Engine Coolant Temp (C or F)
    PID_INTAKE_TEMP,                // 010F: Intake Air Temp (C or F)
    PID_THROTTLE_POS,               // 0111: Throttle Position (%)
    PID_ENGINE_LOAD,                // 0104: Calculated Engine Load (%)
    PID_MAP_BOOST,                  // 010B: Manifold Absolute Pressure / Boost
    PID_MAF_AIR_FLOW,               // 0110: Mass Air Flow (g/s)
    PID_SHORT_FUEL_TRIM,            // 0106: Short Term Fuel Trim Bank 1 (%)
    PID_LONG_FUEL_TRIM,             // 0107: Long Term Fuel Trim Bank 1 (%)
    PID_TIMING_ADVANCE,             // 010E: Ignition Timing Advance (deg)
    PID_FUEL_LEVEL,                 // 012F: Fuel Tank Level Input (%)
    PID_BAROMETRIC_PRESSURE,        // 0133: Barometric Pressure (kPa / PSI)
    PID_CATALYST_TEMP,              // 013C: Catalyst Temperature (C or F)
    PID_ECU_VOLTAGE,                // 0142: ECU / Battery Voltage (V)
    PID_AMBIENT_TEMP,               // 0146: Ambient Air Temp (C or F)
    PID_OIL_TEMP,                   // 015C: Engine Oil Temp (C or F)
    PID_ENGINE_RUN_TIME,            // 011F: Engine Run Time (seconds)
    PID_DISTANCE_MIL,               // 0121: Distance with CEL active
    PID_BATTERY_VOLTAGE_ELM,        // "AT RV" voltage from adapter
    PID_COUNT                       // Total number of supported PIDs
} obd_pid_id_t;

// PID Metadata Definition
typedef struct {
    obd_pid_id_t id;
    const char* code_str;     // e.g. "010C"
    const char* short_name;   // e.g. "RPM"
    const char* long_name;    // e.g. "Engine Speed"
    const char* unit_metric;  // e.g. "RPM", "km/h", "°C"
    const char* unit_imperial;// e.g. "RPM", "MPH", "°F"
    float min_val;
    float max_val;
    float warn_val;
    float redline_val;
} pid_metadata_t;

// Live Vehicle Telemetry State
typedef struct {
    float values[PID_COUNT];
    bool  available[PID_COUNT];
    uint32_t last_update_ms[PID_COUNT];

    float peak_rpm;
    float peak_speed;
    float peak_coolant;
    float peak_load;

    char dtcs[MAX_DTC_CODES][8];
    int  dtc_count;
    bool cel_active;

    connection_mode_t   conn_mode;
    connection_status_t conn_status;
    char                status_message[64];
    uint32_t            packets_received;
    uint32_t            responses_per_second;
    char                target_ip[32];
    uint16_t            target_port;
} vehicle_telemetry_t;

#pragma pack(push, 1)
typedef struct {
    uint32_t magic;           // 0x56574341 ('VWCA')
    uint16_t packet_seq;
    uint16_t rpm;             // RPM * 4
    uint8_t  speed_kmh;
    int8_t   coolant_c;
    int8_t   intake_c;
    uint8_t  throttle_pct;
    uint8_t  engine_load_pct;
    uint16_t map_kpa;
    uint16_t maf_gps;         // g/s * 100
    int16_t  stft_pct;        // trim * 100
    int16_t  ltft_pct;        // trim * 100
    int8_t   timing_deg;
    uint8_t  fuel_level_pct;
    uint16_t ecu_mv;          // millivolts
    uint8_t  dtc_count;
    uint8_t  flags;           // bit 0: CEL active, bit 1: reverse gear, etc.
    uint16_t checksum;
} esp32_telemetry_packet_t;
#pragma pack(pop)

void telemetry_init(void);
void telemetry_cleanup(void);
void telemetry_set_mode(connection_mode_t mode, const char* ip, uint16_t port);
void telemetry_update(void);
void telemetry_request_dtcs(void);
void telemetry_clear_dtcs(void);
void telemetry_reset_peaks(void);

const pid_metadata_t* telemetry_get_metadata(obd_pid_id_t pid);
float telemetry_get_value(obd_pid_id_t pid, units_system_t units);
const char* telemetry_get_unit(obd_pid_id_t pid, units_system_t units);

extern vehicle_telemetry_t g_telemetry;

#ifdef __cplusplus
}
#endif

#endif // TELEMETRY_H
