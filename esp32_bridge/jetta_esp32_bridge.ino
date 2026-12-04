/*
 * 2013 VW Jetta SE (2.5L 07K) ESP32 High-Speed CAN & OBD-II Bridge
 * 
 * Hardware:
 *   - ESP32 Development Board (ESP32-WROOM-32)
 *   - SN65HVD230 3.3V CAN Bus Transceiver (or MCP2515 module)
 *     - ESP32 GPIO 4  -> CAN TX (Transceiver CTX)
 *     - ESP32 GPIO 5  -> CAN RX (Transceiver CRX)
 *     - 3.3V & GND
 *   - OBD-II Port Connections:
 *     - Pin 6:  CAN-High
 *     - Pin 14: CAN-Low
 *     - Pin 4/5: Chassis / Signal Ground
 *     - Pin 16: 12V Battery Power (step down via 12V->5V buck converter to ESP32 VIN)
 * 
 * Functions:
 *   - Creates 2.4 GHz Wi-Fi Hotspot: "VW_JETTA_CAN" (Password: "volkswagen")
 *   - Reads VW High-Speed CAN bus (500 kbps) or queries standard OBD-II PIDs
 *   - Broadcasts binary telemetry packet at 50Hz over UDP to port 35555
 *   - Compatible with Nintendo 3DS Telemetry App (Option B)
 */

#include <WiFi.h>
#include <WiFiUdp.h>
#include "driver/twai.h" // ESP32 Two-Wire Automotive Interface (CAN Controller)

// Wi-Fi Access Point Configuration
const char* AP_SSID = "VW_JETTA_CAN";
const char* AP_PASS = "volkswagen";
const uint16_t UDP_PORT = 35555;

// CAN Bus GPIO Pins for SN65HVD230
#define CAN_TX_PIN GPIO_NUM_4
#define CAN_RX_PIN GPIO_NUM_5

WiFiUDP udp;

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
    uint8_t  flags;           // bit 0: CEL active
    uint16_t checksum;
} esp32_telemetry_packet_t;
#pragma pack(pop)

static esp32_telemetry_packet_t g_packet;
static uint16_t s_seq = 0;
static uint32_t s_last_broadcast = 0;

void setupCAN() {
    twai_general_config_t g_config = TWAI_GENERAL_CONFIG_DEFAULT(CAN_TX_PIN, CAN_RX_PIN, TWAI_MODE_NORMAL);
    // VW PQ35 / Jetta CAN bus runs at 500 kbps
    twai_timing_config_t t_config = TWAI_TIMING_CONFIG_500KBITS();
    twai_filter_config_t f_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();

    if (twai_driver_install(&g_config, &t_config, &f_config) == ESP_OK) {
        twai_start();
        Serial.println("[CAN] TWAI CAN driver initialized at 500 kbps.");
    } else {
        Serial.println("[CAN] Driver install failed!");
    }
}

// Send standard OBD-II PID query onto CAN Bus (ID 0x7DF)
void sendOBDPIDQuery(uint8_t pid) {
    twai_message_t tx_msg;
    tx_msg.identifier = 0x7DF; // Standard 11-bit OBD-II Functional Broadcast ID
    tx_msg.extd = 0;
    tx_msg.rtr = 0;
    tx_msg.data_length_code = 8;
    tx_msg.data[0] = 0x02;     // 2 bytes following
    tx_msg.data[1] = 0x01;     // Mode 01 (Show Current Data)
    tx_msg.data[2] = pid;      // PID requested
    tx_msg.data[3] = 0x55;     // Padding bytes (SAE J1979)
    tx_msg.data[4] = 0x55;
    tx_msg.data[5] = 0x55;
    tx_msg.data[6] = 0x55;
    tx_msg.data[7] = 0x55;

    twai_transmit(&tx_msg, pdMS_TO_TICKS(10));
}

void processCANMessage(const twai_message_t& msg) {
    // 1. Direct VW Passive Broadcast Frames (Instantaneous, 0ms latency):
    // ID 0x280: Engine Data 1 (Broadcast by Bosch ME7.1.1 / ME9 / MED9 on 2.5L 07K)
    if (msg.identifier == 0x280 && msg.data_length_code >= 8) {
        // Byte 2 & 3: Engine RPM = ((Byte 3 * 256) + Byte 2) / 4
        uint16_t raw_rpm = (msg.data[3] << 8) | msg.data[2];
        g_packet.rpm = raw_rpm; // stored as RPM * 4
        // Byte 5: Throttle / Accelerator Pedal Position (0 - 255 -> 0 - 100%)
        g_packet.throttle_pct = (msg.data[5] * 100) / 255;
        return;
    }

    // ID 0x288: Engine Data 2 (Coolant Temp)
    if (msg.identifier == 0x288 && msg.data_length_code >= 8) {
        // Byte 1: Coolant Temp (°C) = Byte 1 * 0.75 - 48
        g_packet.coolant_c = (int8_t)((msg.data[1] * 0.75f) - 48.0f);
        return;
    }

    // ID 0x5A0 / 0x320: Wheel Speed / Vehicle Speed
    if ((msg.identifier == 0x5A0 || msg.identifier == 0x320) && msg.data_length_code >= 8) {
        // Byte 2 & 3: Speed in km/h = ((Byte 3 * 256) + Byte 2) / 100
        uint16_t spd_raw = (msg.data[3] << 8) | msg.data[2];
        g_packet.speed_kmh = (uint8_t)(spd_raw / 100);
        return;
    }

    // 2. OBD-II Active Diagnostic Responses (ID 0x7E8 from Engine ECU):
    if (msg.identifier == 0x7E8 && msg.data_length_code >= 4) {
        if (msg.data[1] == 0x41) { // Mode 01 Response
            uint8_t pid = msg.data[2];
            uint8_t A = msg.data[3];
            uint8_t B = (msg.data_length_code >= 5) ? msg.data[4] : 0;

            switch (pid) {
                case 0x05: g_packet.coolant_c     = (int8_t)(A - 40); break;
                case 0x0F: g_packet.intake_c      = (int8_t)(A - 40); break;
                case 0x04: g_packet.engine_load_pct = (A * 100) / 255; break;
                case 0x0B: g_packet.map_kpa       = A; break;
                case 0x10: g_packet.maf_gps       = (A << 8) | B; break;
                case 0x06: g_packet.stft_pct      = (int16_t)((((int)A - 128) * 10000) / 128); break;
                case 0x07: g_packet.ltft_pct      = (int16_t)((((int)A - 128) * 10000) / 128); break;
                case 0x0E: g_packet.timing_deg    = (int8_t)((A / 2) - 64); break;
                case 0x2F: g_packet.fuel_level_pct = (A * 100) / 255; break;
                case 0x42: g_packet.ecu_mv        = (A << 8) | B; break;
            }
        }
    }
}

void setup() {
    Serial.begin(115200);
    Serial.println("\n[INIT] 2013 VW Jetta SE 3DS Telemetry Bridge");

    // Initialize telemetry packet defaults
    memset(&g_packet, 0, sizeof(g_packet));
    g_packet.magic = 0x56574341; // 'VWCA'
    g_packet.ecu_mv = 14200;     // Default 14.2V nominal alternator voltage

    // Setup Wi-Fi SoftAP
    WiFi.mode(WIFI_AP);
    WiFi.softAP(AP_SSID, AP_PASS, 1, 0, 4); // 2.4 GHz channel 1, max 4 clients
    Serial.print("[WIFI] Access Point started: ");
    Serial.println(AP_SSID);
    Serial.print("[WIFI] IP Address: ");
    Serial.println(WiFi.softAPIP());

    udp.begin(UDP_PORT);
    setupCAN();
}

void loop() {
    // 1. Check for incoming CAN messages
    twai_message_t rx_msg;
    while (twai_receive(&rx_msg, 0) == ESP_OK) {
        processCANMessage(rx_msg);
    }

    // 2. Interleave OBD-II PID polling for secondary data (MAP, IAT, Fuel, Voltage)
    static uint32_t last_obd_poll = 0;
    static uint8_t poll_cycle = 0;
    uint32_t now = millis();

    if (now - last_obd_poll >= 50) { // 20 polls/sec
        last_obd_poll = now;
        const uint8_t pids_to_poll[] = { 0x05, 0x0F, 0x04, 0x0B, 0x10, 0x2F, 0x42 };
        sendOBDPIDQuery(pids_to_poll[poll_cycle]);
        poll_cycle = (poll_cycle + 1) % (sizeof(pids_to_poll) / sizeof(pids_to_poll[0]));
    }

    // 3. Broadcast high-speed telemetry packet over UDP to 3DS at 50Hz (every 20ms)
    if (now - s_last_broadcast >= 20) {
        s_last_broadcast = now;
        g_packet.packet_seq = ++s_seq;

        // Compute checksum
        uint16_t sum = 0;
        uint8_t* ptr = (uint8_t*)&g_packet;
        for (size_t i = 0; i < sizeof(g_packet) - 2; i++) {
            sum += ptr[i];
        }
        g_packet.checksum = sum;

        // Broadcast to 255.255.255.255:35555
        udp.beginPacket(IPAddress(255, 255, 255, 255), UDP_PORT);
        udp.write((const uint8_t*)&g_packet, sizeof(g_packet));
        udp.endPacket();
    }
}
