#ifndef TELEMETRY_H
#define TELEMETRY_H

#include <3ds.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MAX_GAUGE_SLOTS 8
#define MAX_DTC_CODES   16
#define G_TRAIL_LENGTH  24

// Connection Modes
typedef enum {
    CONN_MODE_ELM327_WIFI  = 0, // Option A: ELM327 Wi-Fi adapter
    CONN_MODE_ESP32_BRIDGE = 1  // Option B: High-speed ESP32 CAN + GPS Bridge (50Hz)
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
    UNITS_IMPERIAL = 0, // MPH, °F, PSI, lb-ft, Bar, Miles
    UNITS_METRIC   = 1  // km/h, °C, kPa, Nm, Bar, Kilometers
} units_system_t;

// Door Status Bitmasks (PID_DOOR_STATUS_MASK)
#define DOOR_DRIVER_MASK      (1 << 0)
#define DOOR_PASSENGER_MASK   (1 << 1)
#define DOOR_REAR_LEFT_MASK   (1 << 2)
#define DOOR_REAR_RIGHT_MASK  (1 << 3)
#define TRUNK_MASK            (1 << 4)
#define HOOD_MASK             (1 << 5)

// Lights Status Bitmasks (PID_LIGHTS_MASK)
#define LIGHT_LOW_BEAM_MASK   (1 << 0)
#define LIGHT_HIGH_BEAM_MASK  (1 << 1)
#define LIGHT_TURN_LEFT_MASK  (1 << 2)
#define LIGHT_TURN_RIGHT_MASK (1 << 3)
#define LIGHT_BRAKE_MASK      (1 << 4)
#define LIGHT_FOG_MASK        (1 << 5)

// TCC Lockup States
typedef enum {
    TCC_OPEN = 0,
    TCC_SLIPPING = 1,
    TCC_LOCKED = 2
} tcc_lockup_state_t;

// Transmission Gear IDs (09G 6-Speed Automatic)
typedef enum {
    GEAR_PARK = 0,
    GEAR_REVERSE = 1,
    GEAR_NEUTRAL = 2,
    GEAR_DRIVE = 3,
    GEAR_SPORT = 4,
    GEAR_M1 = 5,
    GEAR_M2 = 6,
    GEAR_M3 = 7,
    GEAR_M4 = 8,
    GEAR_M5 = 9,
    GEAR_M6 = 10
} vag_gear_t;

// Comprehensive PID and Extended VW CAN & GPS Telemetry IDs
typedef enum {
    PID_NONE = 0,
    
    // --- Standard Powertrain PIDs ---
    PID_ENGINE_RPM,                 // 010C: Engine Speed (RPM)
    PID_VEHICLE_SPEED,              // 010D: Speed (km/h or MPH)
    PID_COOLANT_TEMP,               // 0105: Engine Coolant Temp (°C or °F)
    PID_INTAKE_TEMP,                // 010F: Intake Air Temp (°C or °F)
    PID_THROTTLE_POS,               // 0111: Throttle Position (%)
    PID_ENGINE_LOAD,                // 0104: Calculated Engine Load (%)
    PID_MAP_BOOST,                  // 010B: Manifold Absolute Pressure / Boost (PSI / kPa)
    PID_MAF_AIR_FLOW,               // 0110: Mass Air Flow (g/s)
    PID_SHORT_FUEL_TRIM,            // 0106: Short Term Fuel Trim Bank 1 (%)
    PID_LONG_FUEL_TRIM,             // 0107: Long Term Fuel Trim Bank 1 (%)
    PID_TIMING_ADVANCE,             // 010E: Ignition Timing Advance (deg)
    PID_FUEL_LEVEL,                 // 012F: Fuel Tank Level Input (%)
    PID_BAROMETRIC_PRESSURE,        // 0133: Barometric Pressure (kPa / PSI)
    PID_CATALYST_TEMP,              // 013C: Catalyst Temperature (°C or °F)
    PID_ECU_VOLTAGE,                // 0142: ECU / Battery Voltage (V)
    PID_AMBIENT_TEMP,               // 0146: Ambient Air Temp (°C or °F)
    PID_OIL_TEMP,                   // 015C: Engine Oil Temp (°C or °F)
    PID_ENGINE_RUN_TIME,            // 011F: Engine Run Time (seconds)
    PID_DISTANCE_MIL,               // 0121: Distance with CEL active
    PID_BATTERY_VOLTAGE_ELM,        // Adapter Voltage

    // --- Aisin 09G 6-Speed Automatic Transmission Telemetry ---
    PID_CURRENT_GEAR,               // P, R, N, D, S, M1..M6
    PID_TARGET_GEAR,                // Commanded shift gear
    PID_ATF_TEMP,                   // Automatic Transmission Fluid Temp (°C or °F)
    PID_TCC_SLIP_RPM,               // Torque Converter Slip (RPM)
    PID_TCC_LOCKUP_STATE,           // Open, Slipping, Locked

    // --- Chassis, Handling & ABS/ESP Telemetry ---
    PID_WHEEL_SPEED_FL,             // Front Left Wheel Speed
    PID_WHEEL_SPEED_FR,             // Front Right Wheel Speed
    PID_WHEEL_SPEED_RL,             // Rear Left Wheel Speed
    PID_WHEEL_SPEED_RR,             // Rear Right Wheel Speed
    PID_STEERING_ANGLE,             // Steering Wheel Angle (-540° to +540°)
    PID_BRAKE_PRESSURE,             // Brake Master Cylinder Pressure (Bar / PSI)
    PID_G_FORCE_LAT,                // Lateral G-Force (+/- G)
    PID_G_FORCE_LON,                // Longitudinal G-Force (+/- G)
    PID_YAW_RATE,                   // Yaw Rotation Rate (deg/s)
    PID_ESP_INTERVENTION,           // Traction / ESP Active (0 or 1)

    // --- Deep 2.5L 5-Cylinder (07K) Combustion Telemetry ---
    PID_CYL1_KNOCK,                 // Cylinder 1 Knock Retard (deg)
    PID_CYL2_KNOCK,                 // Cylinder 2 Knock Retard (deg)
    PID_CYL3_KNOCK,                 // Cylinder 3 Knock Retard (deg)
    PID_CYL4_KNOCK,                 // Cylinder 4 Knock Retard (deg)
    PID_CYL5_KNOCK,                 // Cylinder 5 Knock Retard (deg)
    PID_CYL1_MISFIRE,               // Cylinder 1 Misfire Count
    PID_CYL2_MISFIRE,               // Cylinder 2 Misfire Count
    PID_CYL3_MISFIRE,               // Cylinder 3 Misfire Count
    PID_CYL4_MISFIRE,               // Cylinder 4 Misfire Count
    PID_CYL5_MISFIRE,               // Cylinder 5 Misfire Count
    PID_CALCULATED_TORQUE,          // Engine Crank Torque (Nm or lb-ft)
    PID_LAMBDA_AFR,                 // Wideband Air-Fuel Ratio (e.g. 14.7)
    PID_VVT_CAM_ANGLE,              // Intake Cam Advance (deg)

    // --- Body, Lighting & Comfort Telemetry ---
    PID_DOOR_STATUS_MASK,           // Bitmask of doors, trunk, hood
    PID_LIGHTS_MASK,                // Bitmask of lights & blinkers
    PID_SEATBELT_MASK,              // Bitmask of seatbelts
    PID_FUEL_LITERS,                // Precise Fuel Tank Volume (Liters or Gallons)

    // --- Climate & HVAC Telemetry ---
    PID_AC_PRESSURE,                // Refrigerant Line Pressure (Bar)
    PID_AC_TORQUE_LOAD,             // A/C Compressor Absorbed Torque (Nm)
    PID_EVAP_TEMP,                  // A/C Evaporator Temp (°C or °F)

    // --- Live Satellite GPS Navigation Data (From ESP32 NEO-6M) ---
    PID_GPS_LATITUDE,               // Decimal Latitude (e.g. 30.2672 N)
    PID_GPS_LONGITUDE,              // Decimal Longitude (e.g. -97.7431 W)
    PID_GPS_HEADING,                // Compass Heading Course (0.0° - 359.9°)
    PID_GPS_SPEED,                  // True Ground Speed (Doppler GPS)
    PID_GPS_ALTITUDE,               // Elevation (Meters or Feet)
    PID_GPS_SATELLITES,             // Satellites in view/locked (e.g. 9)
    PID_GPS_FIX_STATUS,             // 0: No Fix, 1: 2D/3D Satellite Lock

    PID_COUNT                       // Total number of supported metrics
} obd_pid_id_t;

typedef struct {
    obd_pid_id_t id;
    const char* code_str;
    const char* short_name;
    const char* long_name;
    const char* unit_metric;
    const char* unit_imperial;
    float min_val;
    float max_val;
    float warn_val;
    float redline_val;
} pid_metadata_t;

typedef struct {
    float values[PID_COUNT];
    bool  available[PID_COUNT];
    uint32_t last_update_ms[PID_COUNT];

    // Peak tracking
    float peak_rpm;
    float peak_speed;
    float peak_coolant;
    float peak_load;
    float peak_lat_g;
    float peak_torque;

    // G-meter trail history for friction circle
    float g_trail_x[G_TRAIL_LENGTH];
    float g_trail_y[G_TRAIL_LENGTH];
    int   g_trail_head;

    // Diagnostic Trouble Codes (DTCs)
    char dtcs[MAX_DTC_CODES][8];
    int  dtc_count;
    bool cel_active;

    // Connection statistics
    connection_mode_t   conn_mode;
    connection_status_t conn_status;
    char                status_message[64];
    uint32_t            packets_received;
    uint32_t            responses_per_second;
    char                target_ip[32];
    uint16_t            target_port;
} vehicle_telemetry_t;

// Comprehensive 80-Byte Binary Telemetry Packet for Option B (ESP32 CAN + GPS via UDP)
#pragma pack(push, 1)
typedef struct {
    uint32_t magic;             // 0x56574342 ('VWCB' Pro V2)
    uint16_t packet_seq;
    
    // Engine Core
    uint16_t rpm;               // RPM * 4
    uint8_t  speed_kmh;         // Speed in km/h
    int8_t   coolant_c;         // Coolant Temp in °C
    int8_t   intake_c;          // Intake Temp in °C
    uint8_t  throttle_pct;      // Throttle 0-100%
    uint8_t  engine_load_pct;   // Load 0-100%
    uint16_t map_kpa;           // MAP in kPa
    uint16_t maf_gps;           // MAF in (g/s * 100)
    int16_t  stft_pct;          // STFT (trim * 100)
    int16_t  ltft_pct;          // LTFT (trim * 100)
    int8_t   timing_deg;        // Ignition Timing
    uint8_t  fuel_level_pct;    // Fuel 0-100%
    uint16_t ecu_mv;            // Millivolts (e.g. 14200 = 14.2V)
    
    // Transmission (09G)
    uint8_t  current_gear;      // 0:P, 1:R, 2:N, 3:D, 4:S, 5-10: M1..M6
    uint8_t  target_gear;
    int8_t   atf_temp_c;        // Transmission Fluid Temp °C
    int16_t  tcc_slip_rpm;      // Slip RPM
    uint8_t  tcc_state;         // 0: Open, 1: Slip, 2: Locked

    // Chassis & Handling
    uint16_t wheel_speed_fl;    // Speed * 100 (km/h)
    uint16_t wheel_speed_fr;
    uint16_t wheel_speed_rl;
    uint16_t wheel_speed_rr;
    int16_t  steering_angle_deg;// Steering angle (-540 to +540)
    uint16_t brake_pressure_bar;// Brake line pressure (Bar * 10)
    int16_t  lat_g_milli;       // Lateral G * 1000
    int16_t  lon_g_milli;       // Longitudinal G * 1000
    int16_t  yaw_rate_deg_s;    // Yaw rate * 10

    // 2.5L 07K Deep Engine Telemetry
    uint8_t  cyl_knock[5];      // Cyl 1-5 knock retard (deg * 2)
    uint8_t  cyl_misfire[5];    // Cyl 1-5 misfires
    int16_t  engine_torque_nm;  // Crank torque (Nm)
    uint16_t lambda_afr_milli;  // AFR * 100 (e.g. 1470 = 14.70:1)
    int8_t   vvt_cam_angle;     // Intake Cam Advance (deg)
    int8_t   oil_temp_c;        // Oil Temp °C

    // Body, Lighting & HVAC
    uint8_t  doors_mask;        // Bit 0: Driver, 1: Pass, 2: RL, 3: RR, 4: Trunk, 5: Hood
    uint8_t  lights_mask;       // Bit 0: Low, 1: High, 2: Left, 3: Right, 4: Brake
    uint8_t  fuel_liters;       // Liters in tank
    uint8_t  ac_pressure_bar;   // A/C Line Pressure (Bar)
    uint8_t  ac_torque_nm;      // A/C Compressor Absorbed Torque (Nm)
    int8_t   evap_temp_c;       // Evaporator Temp °C

    // Satellite GPS Navigation Data (From ESP32 NEO-6M Module)
    int32_t  gps_lat_e7;        // Latitude * 10,000,000
    int32_t  gps_lon_e7;        // Longitude * 10,000,000
    uint16_t gps_heading_deg;   // Heading in 0.1 deg (0 - 3600)
    uint16_t gps_speed_cms;     // Speed in cm/s
    int16_t  gps_alt_m;         // Altitude in meters
    uint8_t  gps_satellites;    // Satellite count
    uint8_t  gps_fix;           // 0: No Fix, 1: 2D/3D Lock

    uint8_t  dtc_count;
    uint8_t  flags;             // bit 0: CEL active, bit 1: ESP active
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
const char* telemetry_get_gear_string(vag_gear_t gear);

extern vehicle_telemetry_t g_telemetry;

#ifdef __cplusplus
}
#endif

#endif // TELEMETRY_H
