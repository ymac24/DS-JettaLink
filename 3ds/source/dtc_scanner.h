#ifndef DTC_SCANNER_H
#define DTC_SCANNER_H

#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DTC_SCAN_MAX_RESULTS 12

typedef struct {
    char code[8];        // e.g. "P0411"
    char desc[64];       // Plain-English VW 2.5L 07K / 09G description
    bool critical;       // True for red severity
} dtc_entry_t;

typedef struct {
    bool        scan_in_progress;
    bool        clear_armed;
    u64         clear_armed_until_ms;
    u64         last_scan_ms;
    int         code_count;
    int         selected_idx;
    dtc_entry_t codes[DTC_SCAN_MAX_RESULTS];
    char        status_str[64];
} dtc_scanner_state_t;

extern dtc_scanner_state_t g_dtc_scanner;

void dtc_scanner_init(void);
void dtc_scanner_cleanup(void);
void dtc_scanner_update(float current_rpm);

// On-demand OBD-II Mode 03 Scan & 2-Step Safe Mode 04 Clear (Engine OFF required)
void dtc_scanner_request_scan(void);
bool dtc_scanner_arm_clear(float current_rpm);
bool dtc_scanner_confirm_clear(float current_rpm);
void dtc_scanner_cancel_clear(void);
void dtc_scanner_cycle_selection(int delta);

// Called by media_bridge when 'VWDT' packet arrives from ESP32
void dtc_scanner_on_raw_codes(const uint16_t* raw_codes, int count);

// Offline VW 2.5L 07K / 09G fault dictionary lookup
const char* dtc_lookup_vw_07k_desc(const char* code, bool* out_critical);

#ifdef __cplusplus
}
#endif

#endif // DTC_SCANNER_H
