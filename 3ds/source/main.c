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
#include "power_manager.h"
#include "trip_logger.h"
#include "worker_thread.h"
#include "media_bridge.h"
#include "led_alerts.h"
#include "reverse_hud.h"
#include "drive_profiles.h"
#include "dtc_scanner.h"
#include "trip_summary.h"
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

    // Initialize all Pro V3.1 subsystems
    theme_init();
    ui_init();
    qr_manager_init();
    telemetry_init();
    nav_init();
    audio_init();
    media_bridge_init();
    led_alerts_init();
    reverse_hud_init();
    drive_profiles_init();
    dtc_scanner_init();
    trip_summary_init();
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
    trip_logger_init();
    power_manager_init();
    layout_init(); // Loads SD preferences and synchronizes defaults
    power_sync_with_layout();
    worker_thread_init(); // Offload UDP telemetry + NDSP synth to Core 1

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
        power_manager_update();

        // First-Boot Hardware Profile Selector (Old 3DS vs New 3DS)
        if (power_needs_hw_selector()) {
            last_time = current_time;
            ui_handle_hw_selector_input(touch, kDown);
            C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
            C2D_TargetClear(top_left, C2D_Color32(10, 14, 22, 255));
            C2D_SceneBegin(top_left);
            ui_render_hw_selector_top();
            C2D_TargetClear(bottom, C2D_Color32(15, 20, 30, 255));
            C2D_SceneBegin(bottom);
            ui_render_hw_selector_bottom();
            C3D_FrameEnd();
            continue;
        }

        // Power Saver Frame/Update Limiter (5, 10, 25, 50, Unlimited) + 4.4 Parked 5 FPS Sleep
        if (!power_should_run_tick(current_time, kDown)) {
            gspWaitForVBlank();
            continue;
        }

        float dt_sec = (float)(current_time - last_time) / 1000.0f;
        if (dt_sec <= 0.0f || dt_sec > 0.25f) dt_sec = 0.02f;
        last_time = current_time;

        // 1. Telemetry Update (Runs on Core 1 worker thread when active; Core 0 fallback)
        if (!worker_thread_is_running()) {
            telemetry_update();
        }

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

        // Throttled 1Hz RTC calendar read (saves 60Hz localtime overhead)
        static u64 s_last_rtc_ms = 0;
        static int s_cached_hour = 12, s_cached_min = 0, s_cached_yday = 180;
        if (s_last_rtc_ms == 0 || (current_time - s_last_rtc_ms) >= 1000) {
            s_last_rtc_ms = current_time;
            time_t rawtime;
            time(&rawtime);
            struct tm* timeinfo = localtime(&rawtime);
            if (timeinfo) {
                s_cached_hour = timeinfo->tm_hour;
                s_cached_min  = timeinfo->tm_min;
                s_cached_yday = timeinfo->tm_yday + 1;
            }
        }
        int hour = s_cached_hour;
        float local_hour_f = (float)s_cached_hour + ((float)s_cached_min / 60.0f);

        // 2. Subsystem Updates (background subsystems execute only when enabled)
        power_manager_update_vehicle(rpm, speed_mph, kDown, kHeld);
        dead_reckoning_update(lat, lon, heading, gps_fix, gps_sats, speed_kmh, steering_deg, dt_sec);
        float nav_lat = dead_reckoning_is_enabled() ? dead_reckoning_get_lat() : lat;
        float nav_lon = dead_reckoning_is_enabled() ? dead_reckoning_get_lon() : lon;
        float nav_hdg = dead_reckoning_is_enabled() ? dead_reckoning_get_heading() : heading;

        nav_update();
        audio_update();
        if (worker_thread_is_running()) {
            worker_thread_set_parked_mode(g_power.parked_deep_sleep_active);
            worker_thread_post_synth_inputs(rpm, throttle_pct, map_kpa, current_gear, speed_mph, lat_g);
        } else {
            synth_update(rpm, throttle_pct, map_kpa, current_gear, speed_mph, lat_g);
            audio_stream_refill();
            media_bridge_update();
        }
        safety_monitor_update(nav_lat, nav_lon, speed_mph, nav_hdg, ws_fl, ws_fr, ws_rl, ws_rr, steering_deg);
        speed_limit_update(speed_mph, nav_lat, nav_lon);

        if (trip_logger_is_enabled()) {
            trip_logger_push_sample((uint32_t)current_time, rpm, speed_mph, throttle_pct,
                                    ect_c, atf_c, ecu_volt, nav_lat, nav_lon,
                                    g_env_grade.current_grade_pct);
            if (!worker_thread_is_running()) {
                trip_logger_flush_if_needed();
            }
        }
        layout_flush_pending_save(false);

        if (g_fuel_coach.coach_enabled) {
            fuel_coach_update(speed_mph, maf_gps, throttle_pct, rpm, dt_sec);
        }
        if (g_powertrain.shift_analyzer_enabled || g_powertrain.carbon_check_enabled ||
            g_powertrain.octane_meter_enabled || g_powertrain.cold_protection_enabled) {
            powertrain_health_update(rpm, throttle_pct, map_kpa, baro_kpa, current_gear, target_gear,
                                     ect_c, atf_c, speed_mph, cyl_knock, ac_press_bar, dt_sec);
        }
        if (g_brake_thermal.enabled) {
            brake_thermal_update(brake_press_bar, speed_mph, lon_g, ambient_f, dt_sec);
        }
        if (g_env_grade.black_ice_enabled || g_env_grade.grade_advisor_enabled) {
            env_grade_update(ambient_c, baro_kpa, gps_alt_m, speed_mph,
                             (vag_gear_t)current_gear, g_brake_thermal.rotor_temp_f, brake_press_bar, dt_sec);
        }
        if (g_battery_monitor.enabled) {
            battery_monitor_update(ecu_volt, rpm, lights_mask, ac_load_nm, dt_sec);
        }
        day_night_update(headlights_on, nav_lat, nav_lon, s_cached_yday, local_hour_f);
        config_sync_update();

        // Pro V3.1 Subsystems Update (Auto-Reverse, DTC Scanner, Trip Summary/Pin, RGB LED, Touch Lock)
        reverse_hud_update(current_gear, steering_deg, speed_mph, doors_mask);
        dtc_scanner_update(rpm);
        trip_summary_update(rpm, speed_mph, ect_c, atf_c, g_telemetry.values[PID_OIL_TEMP],
                            g_brake_thermal.rotor_temp_f, ecu_volt,
                            g_fuel_coach.trip_distance_miles, g_fuel_coach.avg_trip_mpg,
                            g_fuel_coach.trip_fuel_cost, nav_lat, nav_lon, gps_fix);
        controls_update_touch_lock_hold(kHeld);

        static uint32_t s_prev_nav_callout_ts = 0;
        if (g_nav.active_callout.is_active && g_nav.active_callout.trigger_timestamp_ms != s_prev_nav_callout_ts) {
            s_prev_nav_callout_ts = g_nav.active_callout.trigger_timestamp_ms;
            led_alerts_trigger_nav_pulse();
        }
        bool crit_led = (g_brake_thermal.enabled && g_brake_thermal.fade_alert) ||
                        (g_powertrain.cold_protection_enabled && g_powertrain.cold_warning_trigger) ||
                        (ect_c > 107.0f) || (g_dtc_scanner.code_count > 0);
        bool low_batt_led = (!g_power.ac_charging && g_power.battery_level > 0 && g_power.battery_level <= 2);
        led_alerts_update(rpm, current_gear, crit_led,
                          (g_env_grade.black_ice_enabled && g_env_grade.ice_warning_active),
                          (g_safety.camera_alerts_enabled && g_safety.active_alert.active),
                          low_batt_led);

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

        // Mii Co-Pilot animation update (only when visible)
        if (g_mii.mode != MII_MODE_OFF) {
            int nav_turn = g_nav.is_navigating ? g_nav.turn_direction : 0;
            bool music_playing = audio_is_active_playing();
            mii_copilot_update(lat_g, lon_g, speed_mph, rpm, nav_turn, music_playing,
                               doors_mask, seatbelt_latched, headlights_on, hour, dt_sec);
        }

        qr_manager_update();

        // 3. User Input Handling
        ui_handle_keys(kDown, kHeld);
        ui_handle_touch(touch, kDown);

        // 4. Render Pipeline (Static Dial Bake + Active-Eye & Idle-Bottom Throttling)
        layout_config_t* cfg = layout_get_current();

        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
        ui_prepare_baked_dials(theme_get_palette(), cfg);

        // Top Screen Left Eye
        C2D_TargetClear(top_left, C2D_Color32(10, 10, 10, 255));
        C2D_SceneBegin(top_left);
        ui_render_top_screen(GFX_TOP, GFX_LEFT);

        // Top Screen Right Eye (Only when 3D depth enabled and slider up)
        float slider = osGet3DSliderState();
        if (slider > 0.0f && cfg && cfg->stereo_3d_depth_enabled) {
            C2D_TargetClear(top_right, C2D_Color32(10, 10, 10, 255));
            C2D_SceneBegin(top_right);
            ui_render_top_screen(GFX_TOP, GFX_RIGHT);
        }

        // Bottom Screen (Throttles to 30Hz idle when enabled; wakes to 60Hz on touch/keys/prompts)
        if (power_should_render_bottom(kDown, kHeld) || g_power.low_battery_prompt_active ||
            g_day_night.stealth_prompt_active) {
            C2D_TargetClear(bottom, C2D_Color32(15, 15, 20, 255));
            C2D_SceneBegin(bottom);
            ui_render_bottom_screen();
        }

        C3D_FrameEnd();
    }

    // Clean Subsystem Shutdown (Join Core 1 first, flush CSV & pending SD saves, restore LCD)
    worker_thread_cleanup();
    trip_logger_cleanup();
    power_manager_cleanup();
    layout_flush_pending_save(true);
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
    trip_summary_cleanup();
    dtc_scanner_cleanup();
    drive_profiles_cleanup();
    reverse_hud_cleanup();
    led_alerts_cleanup();
    media_bridge_cleanup();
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
