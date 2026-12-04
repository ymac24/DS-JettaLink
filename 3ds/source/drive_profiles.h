#ifndef DRIVE_PROFILES_H
#define DRIVE_PROFILES_H

#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DRIVE_PROFILE_COUNT 3

typedef struct {
    bool    valid;
    char    name[24];
    uint8_t style;
    uint8_t theme;
    uint8_t split_left_pane;
    uint8_t split_right_pane;
    bool    synth_master_enabled;
    uint8_t synth_tone_mode;
    bool    stereo_3d_depth_enabled;
    bool    perspective_3d_map_enabled;
    bool    speed_auto_zoom_enabled;
    uint8_t nav_verbosity;
    bool    stealth_blackout_enabled;
    bool    power_saver_enabled;
} drive_profile_slot_t;

typedef struct {
    int                  active_slot;
    drive_profile_slot_t slots[DRIVE_PROFILE_COUNT];
    char                 status_str[64];
} drive_profiles_state_t;

extern drive_profiles_state_t g_drive_profiles;

void drive_profiles_init(void);
void drive_profiles_cleanup(void);

bool drive_profiles_load_from_sd(void);
bool drive_profiles_save_to_sd(void);

void drive_profiles_save_current_to_slot(int slot);
void drive_profiles_apply_slot(int slot);
void drive_profiles_cycle_next(void);

bool drive_profiles_rename_slot(int slot, const char* new_name);
bool drive_profiles_rename_slot_swkbd(int slot);
const char* drive_profiles_get_slot_name(int slot);

#ifdef __cplusplus
}
#endif

#endif // DRIVE_PROFILES_H
