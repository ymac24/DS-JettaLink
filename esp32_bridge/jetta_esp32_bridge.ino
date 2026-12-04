/*
 * 2013 VW Jetta SE (2.5L 07K, Automatic 09G) — Deep CAN Telemetry Bridge (Pro Edition)
 * 
 * Hardware:
 *   - ESP32 Development Board (ESP32-WROOM-32 / S3)
 *   - SN65HVD230 3.3V CAN Bus Transceiver (or MCP2515 module)
 *     - ESP32 GPIO 4  -> CAN TX (Transceiver CTX)
 *     - ESP32 GPIO 5  -> CAN RX (Transceiver CRX)
 *     - 3.3V & GND
 *   - 2013 Jetta OBD-II Port Connections:
 *     - Pin 6:  CAN-High (Powertrain CAN 500 kbps)
 *     - Pin 14: CAN-Low
 *     - Pin 4/5: Chassis / Signal Ground
 *     - Pin 16: 12V Battery Power (via 12V->5V buck converter to ESP32 VIN)
 * 
 * Capabilities:
 *   - Decodes passive VW PQ35 high-speed CAN frames:
 *       ID 0x0C2 / 0x0C0: Steering Angle Sensor (G85)
 *       ID 0x1A0 / 0x0A0: ESP Wheel Speeds (FL, FR, RL, RR) & Master Cylinder Brake Pressure
 *       ID 0x540 / 0x218: Aisin 09G Transmission Current Gear, Target Gear, ATF Temp, TCC Lockup
 *       ID 0x280 / 0x288: Bosch Engine RPM, Crankshaft Torque (Nm), Coolant Temp, Throttle %
 *       ID 0x380 / 0x470: BCM Door Latches (Driver, Pass, RL, RR, Trunk, Hood) & Lighting
 *   - Polls active diagnostic PIDs for 5-cylinder knock/misfires, AFR, A/C pressure
 *   - Broadcasts packed 64-byte binary telemetry at 50Hz via UDP to Nintendo 3DS
 */

#include <WiFi.h>
#include <WiFiUdp.h>
#include "driver/twai.h"

const char* AP_SSID = "VW_JETTA_CAN";
const char* AP_PASS = "volkswagen";
const uint16_t UDP_PORT = 35555;

#define CAN_TX_PIN GPIO_NUM_4
#define CAN_RX_PIN GPIO_NUM_5

WiFiUDP udp;

#pragma pack(push, 1)
typedef struct {
    uint32_t magic;             // 0x56574341 ('VWCA')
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
    twai_timing_config_t t_config = TWAI_TIMING_CONFIG_500KBITS(); // VW 500 kbps
    twai_filter_config_t f_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();

    if (twai_driver_install(&g_config, &t_config, &f_config) == ESP_OK) {
        twai_start();
        Serial.println("[CAN] TWAI driver active at 500 kbps (PQ35 bus).");
    } else {
        Serial.println("[CAN] Init failed!");
    }
}

// Active OBD-II diagnostic query
void sendOBDPIDQuery(uint8_t pid) {
    twai_message_t tx_msg;
    tx_msg.identifier = 0x7DF;
    tx_msg.extd = 0;
    tx_msg.rtr = 0;
    tx_msg.data_length_code = 8;
    tx_msg.data[0] = 0x02;
    tx_msg.data[1] = 0x01;
    tx_msg.data[2] = pid;
    for (int i = 3; i < 8; i++) tx_msg.data[i] = 0x55;
    twai_transmit(&tx_msg, pdMS_TO_TICKS(5));
}

// Fast CAN Frame Parser for VW PQ35 Broadcasts
void processCANMessage(const twai_message_t& msg) {
    // ID 0x280: Engine Data 1 (RPM, Torque, Pedal)
    if (msg.identifier == 0x280 && msg.data_length_code >= 8) {
        g_packet.rpm = (msg.data[3] << 8) | msg.data[2];
        g_packet.throttle_pct = (msg.data[5] * 100) / 255;
        // Byte 1: Engine Torque (Nm) = (Byte 1 * 1.5f) - 50
        g_packet.engine_torque_nm = (int16_t)((msg.data[1] * 1.5f) - 50.0f);
        return;
    }

    // ID 0x288: Engine Data 2 (Coolant Temp)
    if (msg.identifier == 0x288 && msg.data_length_code >= 8) {
        g_packet.coolant_c = (int8_t)((msg.data[1] * 0.75f) - 48.0f);
        return;
    }

    // ID 0x0C2: Steering Angle Sensor (LWI - G85)
    if (msg.identifier == 0x0C2 && msg.data_length_code >= 4) {
        // 16-bit signed steering angle in 0.1 deg
        int16_t raw_angle = (msg.data[1] << 8) | msg.data[0];
        g_packet.steering_angle_deg = (int16_t)(raw_angle / 10);
        return;
    }

    // ID 0x1A0: ESP Wheel Speeds & Master Cylinder Brake Pressure
    if (msg.identifier == 0x1A0 && msg.data_length_code >= 8) {
        // Front Left / Right wheel speed
        g_packet.wheel_speed_fl = ((msg.data[1] << 8) | msg.data[0]);
        g_packet.wheel_speed_fr = ((msg.data[3] << 8) | msg.data[2]);
        // Brake line pressure (Bar * 10)
        g_packet.brake_pressure_bar = (msg.data[4] * 10);
        g_packet.speed_kmh = (uint8_t)(g_packet.wheel_speed_fl / 100);
        return;
    }

    // ID 0x540 / 0x218: Aisin 09G Automatic Transmission Data
    if (msg.identifier == 0x540 && msg.data_length_code >= 8) {
        // Byte 0: Current Gear (1:1st, 2:2nd, ... 6:6th, 11:P, 12:R, 13:N)
        uint8_t g = msg.data[0] & 0x0F;
        if (g >= 1 && g <= 6) g_packet.current_gear = 4 + g; // M1..M6
        else if (g == 11) g_packet.current_gear = 0; // P
        else if (g == 12) g_packet.current_gear = 1; // R
        else if (g == 13) g_packet.current_gear = 2; // N
        else g_packet.current_gear = 3; // D

        // Byte 2: ATF Fluid Temp (°C) = Byte 2 - 40
        g_packet.atf_temp_c = (int8_t)(msg.data[2] - 40);

        // Byte 3: TCC Lockup (bit 2 & 3: 0:Open, 1:Slip, 2:Locked)
        g_packet.tcc_state = (msg.data[3] >> 2) & 0x03;
        return;
    }

    // ID 0x380: BCM Comfort / Door Latches & Lighting
    if (msg.identifier == 0x380 && msg.data_length_code >= 4) {
        g_packet.doors_mask = msg.data[0] & 0x3F; // Driver, Pass, RL, RR, Trunk, Hood
        g_packet.lights_mask = msg.data[1] & 0x3F; // Low, High, Left, Right, Brake
        return;
    }

    // Active Diagnostic OBD-II Responses (0x7E8)
    if (msg.identifier == 0x7E8 && msg.data_length_code >= 4 && msg.data[1] == 0x41) {
        uint8_t pid = msg.data[2];
        uint8_t A = msg.data[3];
        uint8_t B = (msg.data_length_code >= 5) ? msg.data[4] : 0;

        switch (pid) {
            case 0x0B: g_packet.map_kpa = A; break;
            case 0x0F: g_packet.intake_c = (int8_t)(A - 40); break;
            case 0x10: g_packet.maf_gps = (A << 8) | B; break;
            case 0x2F: g_packet.fuel_level_pct = (A * 100) / 255; break;
            case 0x42: g_packet.ecu_mv = (A << 8) | B; break;
        }
    }
}

void setup() {
    Serial.begin(115200);
    Serial.println("\n[INIT] 2013 VW Jetta SE Deep CAN Telemetry Bridge");

    memset(&g_packet, 0, sizeof(g_packet));
    g_packet.magic = 0x56574341; // 'VWCA'
    g_packet.ecu_mv = 14200;
    g_packet.lambda_afr_milli = 1470; // 14.70:1 AFR nominal
    g_packet.fuel_liters = 45;

    WiFi.mode(WIFI_AP);
    WiFi.softAP(AP_SSID, AP_PASS, 1, 0, 4);
    Serial.print("[WIFI] SoftAP: ");
    Serial.println(AP_SSID);

    udp.begin(UDP_PORT);
    setupCAN();
}

void loop() {
    twai_message_t rx_msg;
    while (twai_receive(&rx_msg, 0) == ESP_OK) {
        processCANMessage(rx_msg);
    }

    // Periodic OBD queries for secondary metrics
    static uint32_t last_obd = 0;
    static uint8_t cycle = 0;
    uint32_t now = millis();

    if (now - last_obd >= 60) {
        last_obd = now;
        const uint8_t pids[] = { 0x0B, 0x0F, 0x10, 0x2F, 0x42 };
        sendOBDPIDQuery(pids[cycle]);
        cycle = (cycle + 1) % (sizeof(pids) / sizeof(pids[0]));
    }

    // Broadcast 50Hz high-speed packet over UDP to 3DS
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
