#include <3ds.h>
#include <citro2d.h>
#include <citro3d.h>
#include <stdio.h>
#include <time.h>
#include "telemetry.h"
#include "theme.h"
#include "layout_manager.h"
#include "navigation.h"
#include "audio_player.h"
#include "sound_synth.h"
#include "safety_monitor.h"
#include "fuel_coach.h"
#include "maintenance.h"
#include "mii_copilot.h"
#include "speed_limit.h"
#include "powertrain_health.h"
#include "brake_thermal.h"
#include "env_grade_advisor.h"
#include "controls_manager.h"
#include "dead_reckoning.h"
#include "battery_monitor.h"
#include "day_night_adapter.h"
#include "config_sync_server.h"
#include "ui.h"
#include "qr_manager.h"

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;

    gfxInitDefault();
    gfxSet3D(true);

    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();

    C3D_RenderTarget* top_left  = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    C3D_RenderTarget* top_right = C2D_CreateScreenTarget(GFX_TOP, GFX_RIGHT);
    C3D_RenderTarget* bottom    = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);

    // Initialize all Pro V2.4 subsystems
    theme_init();
    ui_init();
    qr_manager_init();
    telemetry_init();
    nav_init();
    audio_init();
    synth_init();
    safety_monitor_init();
    fuel_coach_init();
    maintenance_init();
    mii_copilot_init();
    speed_limit_init();
    powertrain_health_init();
    brake_thermal_init();
    env_grade_init();
    controls_init();
    dead_reckoning_init();
    battery_monitor_init();
    day_night_init();
    config_sync_init();
    layout_init(); // Loads SD preferences and synchronizes defaults

    u64 last_time = osGetTime();

    while (aptMainLoop()) {
        hidScanInput();
        u32 kDown = hidKeysDown();
        u32 kHeld = hidKeysHeld();

        // Hold START + SELECT for 1 second to exit
        if ((kHeld & KEY_START) && (kHeld & KEY_SELECT)) {
            break;
        }

        touchPosition touch;
        hidTouchRead(&touch);

        u64 current_time = osGetTime();
        float dt_sec = (float)(current_time - last_time) / 1000.0f;
        if (dt_sec <= 0.0f || dt_sec > 0.2f) dt_sec = 0.02f; // Clamp to ~50Hz
        last_time = current_time;

        // 1. Process 50Hz high-speed CAN + GPS UDP telemetry
        telemetry_update();

        float rpm = telemetry_get_value(PID_ENGINE_RPM, UNITS_IMPERIAL);
        float speed_mph = telemetry_get_value(PID_VEHICLE_SPEED, UNITS_IMPERIAL);
        float throttle_pct = g_telemetry.values[PID_THROTTLE_POS];
        float map_kpa = g_telemetry.values[PID_MAP_BOOST];
        float maf_gps = g_telemetry.values[PID_MAF_AIR_FLOW];
        int   current_gear = (int)g_telemetry.values[PID_CURRENT_GEAR];
        float lat = g_telemetry.values[PID_GPS_LATITUDE];
        float lon = g_telemetry.values[PID_GPS_LONGITUDE];
        float heading = g_telemetry.values[PID_GPS_HEADING];
        float lat_g = g_telemetry.values[PID_G_FORCE_LAT];
        float lon_g = g_telemetry.values[PID_G_FORCE_LON];
        float ws_fl = g_telemetry.values[PID_WHEEL_SPEED_FL];
        float ws_fr = g_telemetry.values[PID_WHEEL_SPEED_FR];
        float ws_rl = g_telemetry.values[PID_WHEEL_SPEED_RL];
        float ws_rr = g_telemetry.values[PID_WHEEL_SPEED_RR];
        float steering_deg = g_telemetry.values[PID_STEERING_ANGLE];
        uint8_t doors_mask = (uint8_t)g_telemetry.values[PID_DOOR_STATUS_MASK];
        bool seatbelt_latched = (g_telemetry.values[PID_SEATBELT_MASK] != 0);
        bool headlights_on = ((uint8_t)g_telemetry.values[PID_LIGHTS_MASK] & 0x01) != 0;
        float brake_press_bar = g_telemetry.values[PID_BRAKE_PRESSURE];
        float ect_c = g_telemetry.values[PID_COOLANT_TEMP];
        float atf_c = g_telemetry.values[PID_ATF_TEMP];
        float baro_kpa = g_telemetry.values[PID_BAROMETRIC_PRESSURE];
        float ac_press_bar = g_telemetry.values[PID_AC_PRESSURE];
        int target_gear = (int)g_telemetry.values[PID_TARGET_GEAR];
        if (target_gear <= 0) target_gear = current_gear;
        float cyl_knock[5] = {
            g_telemetry.values[PID_CYL1_KNOCK],
            g_telemetry.values[PID_CYL2_KNOCK],
            g_telemetry.values[PID_CYL3_KNOCK],
            g_telemetry.values[PID_CYL4_KNOCK],
            g_telemetry.values[PID_CYL5_KNOCK]
        };
        float ambient_c = g_telemetry.values[PID_AMBIENT_TEMP];
        float ambient_f = ambient_c * 1.8f + 32.0f;
        float gps_alt_m = g_telemetry.values[PID_GPS_ALTITUDE];
        float speed_kmh = telemetry_get_value(PID_VEHICLE_SPEED, UNITS_METRIC);
        bool gps_fix = (g_telemetry.values[PID_GPS_FIX_STATUS] >= 1.0f);
        int gps_sats = (int)g_telemetry.values[PID_GPS_SATELLITES];
        float ecu_volt = g_telemetry.values[PID_ECU_VOLTAGE];
        uint8_t lights_mask = (uint8_t)g_telemetry.values[PID_LIGHTS_MASK];
        float ac_load_nm = g_telemetry.values[PID_AC_TORQUE_LOAD];

        time_t rawtime;
        time(&rawtime);
        struct tm* timeinfo = localtime(&rawtime);
        int hour = timeinfo ? timeinfo->tm_hour : 12;
        int min = timeinfo ? timeinfo->tm_min : 0;
        int yday = timeinfo ? (timeinfo->tm_yday + 1) : 180;
        float local_hour_f = (float)hour + ((float)min / 60.0f);

        // 2. Subsystem Updates
        dead_reckoning_update(lat, lon, heading, gps_fix, gps_sats, speed_kmh, steering_deg, dt_sec);
        float nav_lat = dead_reckoning_is_enabled() ? dead_reckoning_get_lat() : lat;
        float nav_lon = dead_reckoning_is_enabled() ? dead_reckoning_get_lon() : lon;
        float nav_hdg = dead_reckoning_is_enabled() ? dead_reckoning_get_heading() : heading;

        nav_update();
        audio_update();
        synth_update(rpm, throttle_pct, map_kpa, current_gear, speed_mph, lat_g);
        safety_monitor_update(nav_lat, nav_lon, speed_mph, nav_hdg, ws_fl, ws_fr, ws_rl, ws_rr, steering_deg);
        speed_limit_update(speed_mph, nav_lat, nav_lon);
        fuel_coach_update(speed_mph, maf_gps, throttle_pct, rpm, dt_sec);
        powertrain_health_update(rpm, throttle_pct, map_kpa, baro_kpa, current_gear, target_gear,
                                 ect_c, atf_c, speed_mph, cyl_knock, ac_press_bar, dt_sec);
        brake_thermal_update(brake_press_bar, speed_mph, lon_g, ambient_f, dt_sec);
        env_grade_update(ambient_c, baro_kpa, gps_alt_m, speed_mph,
                         (vag_gear_t)current_gear, g_brake_thermal.rotor_temp_f, brake_press_bar, dt_sec);
        battery_monitor_update(ecu_volt, rpm, lights_mask, ac_load_nm, dt_sec);
        day_night_update(headlights_on, nav_lat, nav_lon, yday, local_hour_f);
        config_sync_update();

        // Edge-triggered Front-Left Driver Audio Alerts for Brake Thermal & Powertrain
        static bool s_prev_fade_alert = false;
        static bool s_prev_cold_alert = false;
        static bool s_prev_flare_alert = false;
        if (g_brake_thermal.enabled && g_brake_thermal.fade_alert && !s_prev_fade_alert) {
            synth_trigger_driver_alert(DRIVER_ALERT_BRAKE_FADE);
            audio_duck_start();
        }
        s_prev_fade_alert = (g_brake_thermal.enabled && g_brake_thermal.fade_alert);

        if (g_powertrain.cold_protection_enabled && g_powertrain.cold_warning_trigger && !s_prev_cold_alert) {
            synth_trigger_driver_alert(DRIVER_ALERT_POWERTRAIN);
            audio_duck_start();
        }
        s_prev_cold_alert = (g_powertrain.cold_protection_enabled && g_powertrain.cold_warning_trigger);

        if (g_powertrain.shift_analyzer_enabled && g_powertrain.last_flare.warning_active && !s_prev_flare_alert) {
            synth_trigger_driver_alert(DRIVER_ALERT_POWERTRAIN);
            audio_duck_start();
        }
        s_prev_flare_alert = (g_powertrain.shift_analyzer_enabled && g_powertrain.last_flare.warning_active);

        // Update odometer on maintenance tracker
        uint32_t current_odo = g_maintenance.current_odometer + (uint32_t)g_fuel_coach.trip_distance_miles;
        maintenance_update_odometer(current_odo);

        // Mii Co-Pilot animation update
        int nav_turn = g_nav.is_navigating ? g_nav.turn_direction : 0;
        bool music_playing = g_audio.is_playing;

        mii_copilot_update(lat_g, lon_g, speed_mph, rpm, nav_turn, music_playing,
                           doors_mask, seatbelt_latched, headlights_on, hour, dt_sec);

        qr_manager_update();

        // 3. User Input Handling
        ui_handle_keys(kDown, kHeld);
        ui_handle_touch(touch, kDown);

        // 4. Render Pipeline
        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);

        // Top Screen Left Eye
        C2D_TargetClear(top_left, C2D_Color32(10, 10, 10, 255));
        C2D_SceneBegin(top_left);
        ui_render_top_screen(GFX_TOP, GFX_LEFT);

        // Top Screen Right Eye (Stereoscopic 3D depth)
        float slider = osGet3DSliderState();
        if (slider > 0.0f) {
            C2D_TargetClear(top_right, C2D_Color32(10, 10, 10, 255));
            C2D_SceneBegin(top_right);
            ui_render_top_screen(GFX_TOP, GFX_RIGHT);
        }

        // Bottom Screen (Interactive Touch UI)
        C2D_TargetClear(bottom, C2D_Color32(15, 15, 20, 255));
        C2D_SceneBegin(bottom);
        ui_render_bottom_screen();

        C3D_FrameEnd();
    }

    // Clean Subsystem Shutdown
    layout_save_to_sd();
    controls_save_to_sd();
    config_sync_cleanup();
    day_night_cleanup();
    battery_monitor_cleanup();
    dead_reckoning_cleanup();
    env_grade_cleanup();
    powertrain_health_cleanup();
    brake_thermal_cleanup();
    speed_limit_cleanup();
    mii_copilot_cleanup();
    maintenance_cleanup();
    fuel_coach_cleanup();
    safety_monitor_cleanup();
    synth_cleanup();
    audio_cleanup();
    nav_cleanup();
    telemetry_cleanup();
    qr_manager_cleanup();
    ui_cleanup();

    C2D_Fini();
    C3D_Fini();
    gfxExit();

    return 0;
}
