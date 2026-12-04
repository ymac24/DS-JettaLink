#include "dtc_scanner.h"
#include "media_bridge.h"
#include <stdio.h>
#include <string.h>

dtc_scanner_state_t g_dtc_scanner;

typedef struct {
    const char* code;
    const char* desc;
    bool        critical;
} vw_dtc_dict_t;

// Built-in offline 2013 VW Jetta SE (2.5L 07K / Aisin 09G) Fault Dictionary
static const vw_dtc_dict_t s_vw_07k_dict[] = {
    { "P0011", "07K VVT Intake Cam Over-Advanced / N205 Valve", true },
    { "P0016", "07K Crank/Cam Correlation (Timing Chain/Sensor)", true },
    { "P0101", "MAF Sensor Range/Performance", false },
    { "P0106", "07K MAP/Baro Sensor Range (Check Intake/Throttle)", false },
    { "P0113", "Intake Air Temp (IAT) Sensor High Input", false },
    { "P0118", "Engine Coolant Temp (G62) Sensor High Input", true },
    { "P0121", "Throttle Position Sensor A Range/Perf", true },
    { "P0128", "Coolant Thermostat Below Regulating Temp", false },
    { "P0130", "O2 Sensor Bank 1 Sensor 1 Malfunction", false },
    { "P0136", "O2 Sensor Bank 1 Sensor 2 Circuit", false },
    { "P0171", "System Too Lean Bank 1 (Check PCV/Vacuum Leak)", false },
    { "P0172", "System Too Rich Bank 1 (Check Injectors/MAF)", false },
    { "P0221", "Throttle Pedal/Body Sensor B Range/Perf", true },
    { "P0300", "Random/Multiple Cylinder Misfire Detected", true },
    { "P0301", "Cylinder 1 Misfire (Check Coil Pack/Plug)", true },
    { "P0302", "Cylinder 2 Misfire (Check Coil Pack/Plug)", true },
    { "P0303", "Cylinder 3 Misfire (Check Coil Pack/Plug)", true },
    { "P0304", "Cylinder 4 Misfire (Check Coil Pack/Plug)", true },
    { "P0305", "Cylinder 5 Misfire (Check Coil Pack/Plug)", true },
    { "P0322", "Engine Speed Sensor (G28) No Signal", true },
    { "P0340", "Camshaft Position Sensor (G40) Circuit", true },
    { "P0341", "Camshaft Position Sensor (G40) Range/Perf", false },
    { "P0411", "07K Secondary Air Injection (SAI) Incorrect Flow", false },
    { "P0420", "Catalyst System Efficiency Below Threshold B1", false },
    { "P0441", "EVAP Incorrect Purge Flow (N80 Purge Valve)", false },
    { "P0442", "EVAP Small Leak Detected (Check Gas Cap/Lines)", false },
    { "P0455", "EVAP Gross Leak Detected (Gas Cap/Canister)", false },
    { "P0456", "EVAP Very Small Leak Detected (N80 / Gas Cap)", false },
    { "P0507", "Idle Air Control RPM Higher Than Expected (PCV)", false },
    { "P0562", "System Voltage Low (Check Battery/Alternator)", true },
    { "P0700", "09G TCM Requested MIL (Read Trans Codes)", true },
    { "P0705", "09G Trans Range Sensor (F125) Circuit", true },
    { "P0715", "09G Input/Turbine Speed Sensor (G182) Circuit", true },
    { "P0722", "09G Output Speed Sensor (G195) No Signal", true },
    { "P0730", "09G Incorrect Gear Ratio / Clutch Slip", true },
    { "P0741", "09G Torque Converter Clutch (TCC) Stuck Off", true },
    { "P0750", "09G Shift Solenoid A (N88) Malfunction", true },
    { "P0776", "09G Pressure Control Solenoid B Stuck Off", true },
    { "P2177", "System Too Lean Off Idle (Vacuum/PCV/MAF)", false },
    { "P2187", "07K Too Lean at Idle (Check Valve Cover PCV)", false },
    { "P2279", "Intake Air System Leak (07K PCV Diaphragm)", false },
    { "U0100", "Lost Comm With Engine Control Module (ECM)", true },
    { "U0101", "Lost Comm With 09G Transmission Module (TCM)", true }
};

static void format_sae_dtc(uint16_t raw, char out[8]) {
    static const char prefixes[4] = { 'P', 'C', 'B', 'U' };
    char pfx = prefixes[(raw >> 14) & 0x03];
    uint8_t d1 = (raw >> 12) & 0x03;
    uint8_t d2 = (raw >> 8)  & 0x0F;
    uint8_t d3 = (raw >> 4)  & 0x0F;
    uint8_t d4 = raw & 0x0F;
    snprintf(out, 8, "%c%u%X%X%X", pfx, (unsigned)d1, (unsigned)d2, (unsigned)d3, (unsigned)d4);
}

const char* dtc_lookup_vw_07k_desc(const char* code, bool* out_critical) {
    if (out_critical) *out_critical = false;
    if (!code) return "Unknown OBD-II Fault";
    int n = (int)(sizeof(s_vw_07k_dict) / sizeof(s_vw_07k_dict[0]));
    for (int i = 0; i < n; i++) {
        if (strcmp(s_vw_07k_dict[i].code, code) == 0) {
            if (out_critical) *out_critical = s_vw_07k_dict[i].critical;
            return s_vw_07k_dict[i].desc;
        }
    }
    if (code[0] == 'P' && code[1] == '0' && code[2] == '7') {
        if (out_critical) *out_critical = true;
        return "09G Automatic Transmission DTC (Check ATF/Solenoids)";
    }
    return "Generic OBD-II Fault Code (Inspect Freeze Frame)";
}

void dtc_scanner_init(void) {
    memset(&g_dtc_scanner, 0, sizeof(g_dtc_scanner));
    strncpy(g_dtc_scanner.status_str, "DTC Scanner: IDLE (Tap Scan)", sizeof(g_dtc_scanner.status_str) - 1);
}

void dtc_scanner_cleanup(void) {
    g_dtc_scanner.scan_in_progress = false;
    g_dtc_scanner.clear_armed = false;
}

void dtc_scanner_update(float current_rpm) {
    u64 now = osGetTime();
    if (g_dtc_scanner.clear_armed && (now > g_dtc_scanner.clear_armed_until_ms || current_rpm >= 50.0f)) {
        g_dtc_scanner.clear_armed = false;
        if (current_rpm >= 50.0f) {
            strncpy(g_dtc_scanner.status_str, "Clear Disarmed (Engine Running)", sizeof(g_dtc_scanner.status_str) - 1);
        } else {
            strncpy(g_dtc_scanner.status_str, "Clear Timed Out (Safe)", sizeof(g_dtc_scanner.status_str) - 1);
        }
    }
    if (g_dtc_scanner.scan_in_progress && (now - g_dtc_scanner.last_scan_ms) > 4000) {
        g_dtc_scanner.scan_in_progress = false;
        strncpy(g_dtc_scanner.status_str, "No ESP32 DTC Reply (Check Bridge)", sizeof(g_dtc_scanner.status_str) - 1);
    }
}

void dtc_scanner_request_scan(void) {
    g_dtc_scanner.scan_in_progress = true;
    g_dtc_scanner.clear_armed = false;
    g_dtc_scanner.last_scan_ms = osGetTime();
    strncpy(g_dtc_scanner.status_str, "Scanning OBD-II Mode 03...", sizeof(g_dtc_scanner.status_str) - 1);
    media_bridge_send_raw_cmd(MEDIA_CMD_DTC_SCAN, 0);
}

bool dtc_scanner_arm_clear(float current_rpm) {
    // STRICT SAFETY GUARD: Refuse Mode 04 clear unless engine is OFF (RPM == 0)
    if (current_rpm >= 50.0f) {
        g_dtc_scanner.clear_armed = false;
        strncpy(g_dtc_scanner.status_str, "BLOCKED: Turn Engine OFF (RPM=0)", sizeof(g_dtc_scanner.status_str) - 1);
        return false;
    }
    g_dtc_scanner.clear_armed = true;
    g_dtc_scanner.clear_armed_until_ms = osGetTime() + 6000;
    strncpy(g_dtc_scanner.status_str, "CONFIRM CLEAR: Press X + Y (6s)", sizeof(g_dtc_scanner.status_str) - 1);
    return true;
}

bool dtc_scanner_confirm_clear(float current_rpm) {
    if (!g_dtc_scanner.clear_armed || current_rpm >= 50.0f) {
        g_dtc_scanner.clear_armed = false;
        return false;
    }
    g_dtc_scanner.clear_armed = false;
    g_dtc_scanner.code_count = 0;
    g_dtc_scanner.selected_idx = 0;
    media_bridge_send_raw_cmd(MEDIA_CMD_DTC_CLEAR, 0);
    strncpy(g_dtc_scanner.status_str, "Mode 04 Clear Sent (0 DTCs)", sizeof(g_dtc_scanner.status_str) - 1);
    return true;
}

void dtc_scanner_cancel_clear(void) {
    g_dtc_scanner.clear_armed = false;
}

void dtc_scanner_cycle_selection(int delta) {
    if (g_dtc_scanner.code_count <= 0) {
        g_dtc_scanner.selected_idx = 0;
        return;
    }
    g_dtc_scanner.selected_idx = (g_dtc_scanner.selected_idx + delta + g_dtc_scanner.code_count) % g_dtc_scanner.code_count;
}

void dtc_scanner_on_raw_codes(const uint16_t* raw_codes, int count) {
    g_dtc_scanner.scan_in_progress = false;
    g_dtc_scanner.code_count = 0;
    g_dtc_scanner.selected_idx = 0;

    if (raw_codes && count > 0) {
        for (int i = 0; i < count && g_dtc_scanner.code_count < DTC_SCAN_MAX_RESULTS; i++) {
            if (raw_codes[i] == 0x0000) continue;
            dtc_entry_t* e = &g_dtc_scanner.codes[g_dtc_scanner.code_count];
            format_sae_dtc(raw_codes[i], e->code);
            bool crit = false;
            const char* desc = dtc_lookup_vw_07k_desc(e->code, &crit);
            strncpy(e->desc, desc, sizeof(e->desc) - 1);
            e->desc[sizeof(e->desc) - 1] = '\0';
            e->critical = crit;
            g_dtc_scanner.code_count++;
        }
    }

    if (g_dtc_scanner.code_count == 0) {
        snprintf(g_dtc_scanner.status_str, sizeof(g_dtc_scanner.status_str), "SCAN OK: 0 Active DTCs (Clean)");
    } else {
        snprintf(g_dtc_scanner.status_str, sizeof(g_dtc_scanner.status_str),
                 "FOUND %d DTC(s) - Tap to Inspect", g_dtc_scanner.code_count);
    }
}
