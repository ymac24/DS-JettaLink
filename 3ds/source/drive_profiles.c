#include "drive_profiles.h"
#include "layout_manager.h"
#include "power_manager.h"
#include "day_night_adapter.h"
#include <stdio.h>
#include <string.h>

#define PROFILES_CONFIG_PATH "sdmc:/3ds/jetta_telemetry_v3_2_bluetooth/profiles.cfg"

drive_profiles_state_t g_drive_profiles;

static void init_default_profiles(void) {
    memset(&g_drive_profiles, 0, sizeof(g_drive_profiles));
    g_drive_profiles.active_slot = 0;

    // Slot 0: Daily Commute
    g_drive_profiles.slots[0].valid                      = true;
    strncpy(g_drive_profiles.slots[0].name, "Daily", sizeof(g_drive_profiles.slots[0].name) - 1);
    g_drive_profiles.slots[0].style                      = (uint8_t)LAYOUT_DUAL_DIAL;
    g_drive_profiles.slots[0].theme                      = (uint8_t)THEME_VW_INDIGO;
    g_drive_profiles.slots[0].split_left_pane            = (uint8_t)SPLIT_PANE_NAV_MAP;
    g_drive_profiles.slots[0].split_right_pane           = (uint8_t)SPLIT_PANE_TELEMETRY_DIALS;
    g_drive_profiles.slots[0].synth_master_enabled       = false;
    g_drive_profiles.slots[0].synth_tone_mode            = (uint8_t)TONE_AUDI_GROUP_B_5CYL;
    g_drive_profiles.slots[0].stereo_3d_depth_enabled    = false;
    g_drive_profiles.slots[0].perspective_3d_map_enabled = false;
    g_drive_profiles.slots[0].speed_auto_zoom_enabled    = true;
    g_drive_profiles.slots[0].nav_verbosity              = (uint8_t)NAV_VERBOSITY_STANDARD;
    g_drive_profiles.slots[0].stealth_blackout_enabled   = false;
    g_drive_profiles.slots[0].power_saver_enabled        = false;

    // Slot 1: Night Highway
    g_drive_profiles.slots[1].valid                      = true;
    strncpy(g_drive_profiles.slots[1].name, "Night Hwy", sizeof(g_drive_profiles.slots[1].name) - 1);
    g_drive_profiles.slots[1].style                      = (uint8_t)LAYOUT_NAV_SPLIT_CLUSTER;
    g_drive_profiles.slots[1].theme                      = (uint8_t)THEME_STEALTH_OLED_RED;
    g_drive_profiles.slots[1].split_left_pane            = (uint8_t)SPLIT_PANE_NAV_MAP;
    g_drive_profiles.slots[1].split_right_pane           = (uint8_t)SPLIT_PANE_SAFETY_WEATHER;
    g_drive_profiles.slots[1].synth_master_enabled       = false;
    g_drive_profiles.slots[1].synth_tone_mode            = (uint8_t)TONE_AUDI_GROUP_B_5CYL;
    g_drive_profiles.slots[1].stereo_3d_depth_enabled    = false;
    g_drive_profiles.slots[1].perspective_3d_map_enabled = false;
    g_drive_profiles.slots[1].speed_auto_zoom_enabled    = true;
    g_drive_profiles.slots[1].nav_verbosity              = (uint8_t)NAV_VERBOSITY_ALERTS_ONLY;
    g_drive_profiles.slots[1].stealth_blackout_enabled   = true;
    g_drive_profiles.slots[1].power_saver_enabled        = false;

    // Slot 2: Sport / Canyon
    g_drive_profiles.slots[2].valid                      = true;
    strncpy(g_drive_profiles.slots[2].name, "Sport", sizeof(g_drive_profiles.slots[2].name) - 1);
    g_drive_profiles.slots[2].style                      = (uint8_t)LAYOUT_RACE_SWEEP;
    g_drive_profiles.slots[2].theme                      = (uint8_t)THEME_GTI_CLARK_PLAID;
    g_drive_profiles.slots[2].split_left_pane            = (uint8_t)SPLIT_PANE_TELEMETRY_DIALS;
    g_drive_profiles.slots[2].split_right_pane           = (uint8_t)SPLIT_PANE_GFORCE_DYNAMICS;
    g_drive_profiles.slots[2].synth_master_enabled       = true;
    g_drive_profiles.slots[2].synth_tone_mode            = (uint8_t)TONE_AUDI_GROUP_B_5CYL;
    g_drive_profiles.slots[2].stereo_3d_depth_enabled    = true;
    g_drive_profiles.slots[2].perspective_3d_map_enabled = true;
    g_drive_profiles.slots[2].speed_auto_zoom_enabled    = true;
    g_drive_profiles.slots[2].nav_verbosity              = (uint8_t)NAV_VERBOSITY_MINIMAL;
    g_drive_profiles.slots[2].stealth_blackout_enabled   = false;
    g_drive_profiles.slots[2].power_saver_enabled        = false;

    snprintf(g_drive_profiles.status_str, sizeof(g_drive_profiles.status_str), "Profile: Daily");
}

void drive_profiles_init(void) {
    init_default_profiles();
    drive_profiles_load_from_sd();
}

void drive_profiles_cleanup(void) {
    drive_profiles_save_to_sd();
}

void drive_profiles_save_current_to_slot(int slot) {
    if (slot < 0 || slot >= DRIVE_PROFILE_COUNT) return;
    layout_config_t* cfg = layout_get_current();
    if (!cfg) return;

    drive_profile_slot_t* p = &g_drive_profiles.slots[slot];
    p->valid                      = true;
    p->style                      = (uint8_t)cfg->style;
    p->theme                      = (uint8_t)theme_get_current();
    p->split_left_pane            = (uint8_t)cfg->split_left_pane;
    p->split_right_pane           = (uint8_t)cfg->split_right_pane;
    p->synth_master_enabled       = g_synth.enabled;
    p->synth_tone_mode            = (uint8_t)g_synth.tone_mode;
    p->stereo_3d_depth_enabled    = cfg->stereo_3d_depth_enabled;
    p->perspective_3d_map_enabled = nav_is_perspective_3d_map_enabled();
    p->speed_auto_zoom_enabled    = nav_is_speed_auto_zoom_enabled();
    p->nav_verbosity              = (uint8_t)nav_get_verbosity();
    p->stealth_blackout_enabled   = day_night_is_stealth_enabled();
    p->power_saver_enabled        = power_saver_is_enabled();

    g_drive_profiles.active_slot = slot;
    drive_profiles_save_to_sd();
    snprintf(g_drive_profiles.status_str, sizeof(g_drive_profiles.status_str), "Saved: %s", p->name);
}

void drive_profiles_apply_slot(int slot) {
    if (slot < 0 || slot >= DRIVE_PROFILE_COUNT) return;
    layout_config_t* cfg = layout_get_current();
    if (!cfg) return;

    drive_profile_slot_t* p = &g_drive_profiles.slots[slot];
    if (!p->valid) return;

    cfg->style                      = (layout_style_id_t)(p->style % LAYOUT_COUNT);
    cfg->theme                      = (dashboard_theme_id_t)(p->theme % THEME_COUNT);
    cfg->split_left_pane            = (split_pane_module_t)(p->split_left_pane % SPLIT_PANE_COUNT);
    cfg->split_right_pane           = (split_pane_module_t)(p->split_right_pane % SPLIT_PANE_COUNT);
    cfg->synth_master_enabled       = p->synth_master_enabled;
    cfg->synth_tone_mode            = p->synth_tone_mode;
    cfg->stereo_3d_depth_enabled    = p->stereo_3d_depth_enabled;
    cfg->perspective_3d_map_enabled = p->perspective_3d_map_enabled;
    cfg->speed_auto_zoom_enabled    = p->speed_auto_zoom_enabled;
    cfg->nav_verbosity              = (nav_verbosity_t)(p->nav_verbosity % 5);
    cfg->stealth_blackout_enabled   = p->stealth_blackout_enabled;

    power_saver_set_enabled(p->power_saver_enabled);
    gfxSet3D(cfg->stereo_3d_depth_enabled);
    layout_apply_to_subsystems();
    layout_request_save_debounced();

    g_drive_profiles.active_slot = slot;
    snprintf(g_drive_profiles.status_str, sizeof(g_drive_profiles.status_str), "Loaded: %s", p->name);
}

void drive_profiles_cycle_next(void) {
    int next = (g_drive_profiles.active_slot + 1) % DRIVE_PROFILE_COUNT;
    drive_profiles_apply_slot(next);
}

bool drive_profiles_rename_slot(int slot, const char* new_name) {
    if (slot < 0 || slot >= DRIVE_PROFILE_COUNT || !new_name || new_name[0] == '\0') return false;
    char clean[24];
    size_t w = 0;
    for (const char* p = new_name; *p && w < sizeof(clean) - 1; p++) {
        if (*p >= 32 && *p <= 126 && *p != '=' && *p != '\r' && *p != '\n') {
            clean[w++] = *p;
        }
    }
    clean[w] = '\0';
    if (w == 0) return false;

    strncpy(g_drive_profiles.slots[slot].name, clean, sizeof(g_drive_profiles.slots[slot].name) - 1);
    g_drive_profiles.slots[slot].name[sizeof(g_drive_profiles.slots[slot].name) - 1] = '\0';
    drive_profiles_save_to_sd();
    snprintf(g_drive_profiles.status_str, sizeof(g_drive_profiles.status_str), "Renamed: %s", clean);
    return true;
}

bool drive_profiles_rename_slot_swkbd(int slot) {
    if (slot < 0 || slot >= DRIVE_PROFILE_COUNT) return false;

    SwkbdState swkbd;
    char input_buf[24];
    memset(input_buf, 0, sizeof(input_buf));

    swkbdInit(&swkbd, SWKBD_TYPE_NORMAL, 2, 20);
    swkbdSetInitialText(&swkbd, g_drive_profiles.slots[slot].name);
    swkbdSetHintText(&swkbd, "Enter Drive Profile Name");
    swkbdSetValidation(&swkbd, SWKBD_NOTEMPTY_NOTBLANK, 0, 0);

    SwkbdButton btn = swkbdInputText(&swkbd, input_buf, sizeof(input_buf));
    if (btn == SWKBD_BUTTON_CONFIRM && input_buf[0] != '\0') {
        return drive_profiles_rename_slot(slot, input_buf);
    }
    return false;
}

const char* drive_profiles_get_slot_name(int slot) {
    if (slot < 0 || slot >= DRIVE_PROFILE_COUNT) return "Profile";
    return g_drive_profiles.slots[slot].name;
}

bool drive_profiles_load_from_sd(void) {
    FILE* f = fopen(PROFILES_CONFIG_PATH, "r");
    if (!f) return false;

    char line[160];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        int idx = -1;
        char nbuf[24];
        int st, th, sl, sr, sm, stn, s3d, m3d, az, nv, stb, pwr;
        if (sscanf(line, "active=%d", &idx) == 1 && idx >= 0 && idx < DRIVE_PROFILE_COUNT) {
            g_drive_profiles.active_slot = idx;
        } else if (sscanf(line, "slot%d_name=%23[^\r\n]", &idx, nbuf) == 2 &&
                   idx >= 0 && idx < DRIVE_PROFILE_COUNT) {
            strncpy(g_drive_profiles.slots[idx].name, nbuf, sizeof(g_drive_profiles.slots[idx].name) - 1);
            g_drive_profiles.slots[idx].name[23] = '\0';
        } else if (sscanf(line, "slot%d_data=%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
                          &idx, &st, &th, &sl, &sr, &sm, &stn, &s3d, &m3d, &az, &nv, &stb, &pwr) == 13 &&
                   idx >= 0 && idx < DRIVE_PROFILE_COUNT) {
            drive_profile_slot_t* p = &g_drive_profiles.slots[idx];
            p->valid                      = true;
            p->style                      = (uint8_t)st;
            p->theme                      = (uint8_t)th;
            p->split_left_pane            = (uint8_t)sl;
            p->split_right_pane           = (uint8_t)sr;
            p->synth_master_enabled       = (sm != 0);
            p->synth_tone_mode            = (uint8_t)stn;
            p->stereo_3d_depth_enabled    = (s3d != 0);
            p->perspective_3d_map_enabled = (m3d != 0);
            p->speed_auto_zoom_enabled    = (az != 0);
            p->nav_verbosity              = (uint8_t)nv;
            p->stealth_blackout_enabled   = (stb != 0);
            p->power_saver_enabled        = (pwr != 0);
        }
    }
    fclose(f);
    return true;
}

bool drive_profiles_save_to_sd(void) {
    FILE* f = fopen(PROFILES_CONFIG_PATH, "w");
    if (!f) return false;

    fprintf(f, "# Jetta 3DS Pro V3.1 Custom Drive Profiles\n");
    fprintf(f, "active=%d\n", g_drive_profiles.active_slot);
    for (int i = 0; i < DRIVE_PROFILE_COUNT; i++) {
        drive_profile_slot_t* p = &g_drive_profiles.slots[i];
        fprintf(f, "slot%d_name=%s\n", i, p->name);
        fprintf(f, "slot%d_data=%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
                i, (int)p->style, (int)p->theme, (int)p->split_left_pane, (int)p->split_right_pane,
                p->synth_master_enabled ? 1 : 0, (int)p->synth_tone_mode,
                p->stereo_3d_depth_enabled ? 1 : 0, p->perspective_3d_map_enabled ? 1 : 0,
                p->speed_auto_zoom_enabled ? 1 : 0, (int)p->nav_verbosity,
                p->stealth_blackout_enabled ? 1 : 0, p->power_saver_enabled ? 1 : 0);
    }
    fclose(f);
    return true;
}
