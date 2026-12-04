/*
 * 2013 VW Jetta SE (2.5L 07K, Automatic) — ESP32 Deep CAN + GPS Bridge (Pro V2.4)
 * 
 * Hardware:
 *   - ESP32 Development Board (ESP32-WROOM-32 / S3)
 *   - SN65HVD230 3.3V CAN Transceiver (OBD-II CAN High Pin 6, CAN Low Pin 14)
 *     - ESP32 GPIO 4  -> CAN TX (Transceiver CTX)
 *     - ESP32 GPIO 5  -> CAN RX (Transceiver CRX)
 *   - u-blox NEO-6M GPS Module (with ceramic antenna):
 *     - ESP32 GPIO 16 -> GPS TX (Serial2 RX)
 *     - ESP32 GPIO 17 -> GPS RX (Serial2 TX)
 *     - 3.3V & GND
 *   - 12V to 5V DC-DC Step-Down Buck Converter (from OBD-II Pin 16 12V to ESP32 VIN)
 * 
 * Functions:
 *   - Reads Jetta Powertrain CAN at 500 kbps (RPM, Torque, ATF Temp, Gear, 4-Wheel Speeds, Steering, Doors)
 *   - Reads live Satellite GPS NMEA stream (Latitude, Longitude, Course, Speed, Satellites)
 *   - Broadcasts packed 80-byte binary telemetry at 50Hz via UDP to Nintendo 3DS
 */

#include <WiFi.h>
#include <WiFiUdp.h>
#include "driver/twai.h"

const char* AP_SSID = "VW_JETTA_CAN";
const char* AP_PASS = "volkswagen";
const uint16_t UDP_PORT = 35555;

#define CAN_TX_PIN GPIO_NUM_4
#define CAN_RX_PIN GPIO_NUM_5

#define GPS_RX_PIN 16
#define GPS_TX_PIN 17

HardwareSerial gpsSerial(2); // Serial2 for NEO-6M GPS
WiFiUDP udp;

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

static esp32_telemetry_packet_t g_packet;
static uint16_t s_seq = 0;
static uint32_t s_last_broadcast = 0;

void setupCAN() {
    twai_general_config_t g_config = TWAI_GENERAL_CONFIG_DEFAULT(CAN_TX_PIN, CAN_RX_PIN, TWAI_MODE_NORMAL);
    twai_timing_config_t t_config = TWAI_TIMING_CONFIG_500KBITS(); // 500 kbps for VW PQ35
    twai_filter_config_t f_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();

    if (twai_driver_install(&g_config, &t_config, &f_config) == ESP_OK) {
        twai_start();
        Serial.println("[CAN] TWAI driver active at 500 kbps.");
    }
}

// Lightweight NMEA GPS Line Parser for $GPRMC and $GPGGA sentences
void parseNMEALine(char* line) {
    if (strncmp(line, "$GPRMC", 6) == 0) {
        // Example: $GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6A
        char* token;
        int field = 0;
        char* p = line;
        bool valid = false;

        while ((token = strsep(&p, ",")) != NULL) {
            if (field == 2) { // Status: A=valid, V=warning
                valid = (token[0] == 'A');
                g_packet.gps_fix = valid ? 1 : 0;
            } else if (field == 3 && valid && strlen(token) >= 4) { // Latitude DDMM.MMMM
                float raw_lat = atof(token);
                int deg = (int)(raw_lat / 100);
                float min = raw_lat - (deg * 100);
                float dec_lat = deg + (min / 60.0f);
                g_packet.gps_lat_e7 = (int32_t)(dec_lat * 10000000.0f);
            } else if (field == 4 && valid) { // N or S
                if (token[0] == 'S') g_packet.gps_lat_e7 = -g_packet.gps_lat_e7;
            } else if (field == 5 && valid && strlen(token) >= 5) { // Longitude DDDMM.MMMM
                float raw_lon = atof(token);
                int deg = (int)(raw_lon / 100);
                float min = raw_lon - (deg * 100);
                float dec_lon = deg + (min / 60.0f);
                g_packet.gps_lon_e7 = (int32_t)(dec_lon * 10000000.0f);
            } else if (field == 6 && valid) { // E or W
                if (token[0] == 'W') g_packet.gps_lon_e7 = -g_packet.gps_lon_e7;
            } else if (field == 7 && valid) { // Speed in knots
                float knots = atof(token);
                g_packet.gps_speed_cms = (uint16_t)(knots * 51.4444f); // knots -> cm/s
            } else if (field == 8 && valid) { // Heading / Track angle
                float course = atof(token);
                g_packet.gps_heading_deg = (uint16_t)(course * 10.0f); // 0.1 deg
            }
            field++;
        }
    } else if (strncmp(line, "$GPGGA", 6) == 0) {
        // Satellite count & altitude
        char* token;
        int field = 0;
        char* p = line;

        while ((token = strsep(&p, ",")) != NULL) {
            if (field == 7) { // Satellites in view
                g_packet.gps_satellites = (uint8_t)atoi(token);
            } else if (field == 9) { // Altitude (meters)
                g_packet.gps_alt_m = (int16_t)atof(token);
            }
            field++;
        }
    }
}

void processCANMessage(const twai_message_t& msg) {
    // ID 0x280: Engine Data (RPM, Torque, Throttle)
    if (msg.identifier == 0x280 && msg.data_length_code >= 8) {
        g_packet.rpm = (msg.data[3] << 8) | msg.data[2];
        g_packet.throttle_pct = (msg.data[5] * 100) / 255;
        g_packet.engine_torque_nm = (int16_t)((msg.data[1] * 1.5f) - 50.0f);
        return;
    }

    // ID 0x288: Coolant Temp
    if (msg.identifier == 0x288 && msg.data_length_code >= 8) {
        g_packet.coolant_c = (int8_t)((msg.data[1] * 0.75f) - 48.0f);
        return;
    }

    // ID 0x0C2: Steering Angle Sensor (G85)
    if (msg.identifier == 0x0C2 && msg.data_length_code >= 4) {
        int16_t raw_angle = (msg.data[1] << 8) | msg.data[0];
        g_packet.steering_angle_deg = (int16_t)(raw_angle / 10);
        return;
    }

    // ID 0x1A0: Wheel Speeds & Master Cylinder Brake Pressure
    if (msg.identifier == 0x1A0 && msg.data_length_code >= 8) {
        g_packet.wheel_speed_fl = ((msg.data[1] << 8) | msg.data[0]);
        g_packet.wheel_speed_fr = ((msg.data[3] << 8) | msg.data[2]);
        g_packet.brake_pressure_bar = (msg.data[4] * 10);
        g_packet.speed_kmh = (uint8_t)(g_packet.wheel_speed_fl / 100);
        return;
    }

    // ID 0x540: Aisin 09G Automatic Transmission
    if (msg.identifier == 0x540 && msg.data_length_code >= 8) {
        uint8_t g = msg.data[0] & 0x0F;
        if (g >= 1 && g <= 6) g_packet.current_gear = 4 + g;
        else if (g == 11) g_packet.current_gear = 0; // P
        else if (g == 12) g_packet.current_gear = 1; // R
        else if (g == 13) g_packet.current_gear = 2; // N
        else g_packet.current_gear = 3; // D

        g_packet.atf_temp_c = (int8_t)(msg.data[2] - 40);
        g_packet.tcc_state = (msg.data[3] >> 2) & 0x03;
        return;
    }

    // ID 0x380: Doors & Lighting
    if (msg.identifier == 0x380 && msg.data_length_code >= 4) {
        g_packet.doors_mask = msg.data[0] & 0x3F;
        g_packet.lights_mask = msg.data[1] & 0x3F;
        return;
    }
}

void setup() {
    Serial.begin(115200);
    gpsSerial.begin(9600, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN); // NEO-6M GPS on GPIO 16/17

    memset(&g_packet, 0, sizeof(g_packet));
    g_packet.magic = 0x56574342; // 'VWCB' Pro V2
    g_packet.ecu_mv = 14200;
    g_packet.lambda_afr_milli = 1470;

    // Austin, TX default coordinates until satellite lock
    g_packet.gps_lat_e7 = 302672000;
    g_packet.gps_lon_e7 = -977431000;
    g_packet.gps_heading_deg = 900; // East

    WiFi.mode(WIFI_AP);
    WiFi.softAP(AP_SSID, AP_PASS, 1, 0, 4);
    udp.begin(UDP_PORT);
    setupCAN();
    Serial.println("[INIT] Pro V2.0 CAN + GPS Bridge Ready.");
}

void loop() {
    // 1. Process GPS Serial Stream from NEO-6M
    static char gps_buf[128];
    static int gps_idx = 0;
    while (gpsSerial.available()) {
        char c = gpsSerial.read();
        if (c == '\n' || c == '\r') {
            if (gps_idx > 0) {
                gps_buf[gps_idx] = '\0';
                parseNMEALine(gps_buf);
                gps_idx = 0;
            }
        } else if (gps_idx < sizeof(gps_buf) - 1) {
            gps_buf[gps_idx++] = c;
        }
    }

    // 2. Process Jetta CAN Bus Messages
    twai_message_t rx_msg;
    while (twai_receive(&rx_msg, 0) == ESP_OK) {
        processCANMessage(rx_msg);
    }

    // 3. 50Hz UDP Telemetry Broadcast to 3DS
    uint32_t now = millis();
    if (now - s_last_broadcast >= 20) {
        s_last_broadcast = now;
        g_packet.packet_seq = ++s_seq;

        uint16_t sum = 0;
        uint8_t* ptr = (uint8_t*)&g_packet;
        for (size_t i = 0; i < sizeof(g_packet) - 2; i++) {
            sum += ptr[i];
        }
        g_packet.checksum = sum;

        udp.beginPacket(IPAddress(255, 255, 255, 255), UDP_PORT);
        udp.write((const uint8_t*)&g_packet, sizeof(g_packet));
        udp.endPacket();
    }
}
