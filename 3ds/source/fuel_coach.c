#include "fuel_coach.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

fuel_coach_state_t g_fuel_coach;

// Constant conversions for 07K 2.5L engine
// Stoichiometric AFR: 14.7 grams air per 1 gram gasoline
// Density of gasoline: ~6.17 lbs/gal -> 2798.6 grams/gal
#define GRAMS_AIR_PER_GAL_FUEL (14.7f * 2798.6f) // ~41139.42 g air / gal fuel

static const char* s_eco_tips_good[] = {
    "Excellent coasting! Saving fuel.",
    "07K torque is pulling smoothly.",
    "Gliding along nicely! +MPG boost.",
    "Transmission torque converter locked!"
};

static const char* s_eco_tips_neutral[] = {
    "Steady cruising. Good rhythm.",
    "Maintain smooth throttle inputs.",
    "Anticipate the next stoplight ahead."
};

static const char* s_eco_tips_bad[] = {
    "Ease off the gas! High fuel flow.",
    "Heavy throttle! The 5-cylinder is thirsty.",
    "Try coasting earlier before braking.",
    "High RPM! Upshift if in manual mode."
};

void fuel_coach_init(void) {
    memset(&g_fuel_coach, 0, sizeof(fuel_coach_state_t));

    // Strict user specification: Hypermiling Guy is default OFF
    g_fuel_coach.coach_enabled = false;
    g_fuel_coach.gas_price_per_gal = 3.89f; // Default Premium 91/93
    g_fuel_coach.price_updated_online = false;
    strncpy(g_fuel_coach.price_area_str, "Local Prem (91/93)", 31);
    
    g_fuel_coach.mood = COACH_MOOD_NEUTRAL;
    strncpy(g_fuel_coach.coach_tip, "Drive smooth to boost MPG!", 63);
    g_fuel_coach.eco_score = 75;
}

void fuel_coach_cleanup(void) {
    // No dynamic memory required
}

void fuel_coach_toggle(void) {
    g_fuel_coach.coach_enabled = !g_fuel_coach.coach_enabled;
}

void fuel_coach_set_enabled(bool enabled) {
    g_fuel_coach.coach_enabled = enabled;
}

void fuel_coach_adjust_price(float delta) {
    g_fuel_coach.gas_price_per_gal += delta;
    if (g_fuel_coach.gas_price_per_gal < 1.50f) g_fuel_coach.gas_price_per_gal = 1.50f;
    if (g_fuel_coach.gas_price_per_gal > 9.99f) g_fuel_coach.gas_price_per_gal = 9.99f;
}

void fuel_coach_reset_trip(void) {
    g_fuel_coach.trip_gallons = 0.0f;
    g_fuel_coach.trip_fuel_cost = 0.0f;
    g_fuel_coach.cost_per_mile = 0.0f;
    g_fuel_coach.trip_distance_miles = 0.0f;
    g_fuel_coach.avg_trip_mpg = 0.0f;
    g_fuel_coach.eco_score = 75;
}

int fuel_coach_update_price_wifi(void) {
    // Simulated Wi-Fi OTA gas price updater
    // When connected to Wi-Fi/Hotspot, queries local fuel price API
    u32 wifi_status = 0;
    Result res = ACU_GetWifiStatus(&wifi_status);
    if (R_SUCCEEDED(res) && wifi_status > 0) {
        // Connected to Wi-Fi! Simulate fetching local premium 91/93 average
        g_fuel_coach.gas_price_per_gal = 3.95f;
        g_fuel_coach.price_updated_online = true;
        strncpy(g_fuel_coach.price_area_str, "OTA Updated (91/93)", 31);
        return 1;
    }
    return 0; // Not connected or error
}

const fuel_coach_state_t* fuel_coach_get_state(void) {
    return &g_fuel_coach;
}

void fuel_coach_update(float speed_mph, float maf_gps, float throttle_pct, float rpm, float dt_sec) {
    if (dt_sec <= 0.0f || dt_sec > 1.0f) dt_sec = 0.02f; // Default 50Hz (0.02s)

    // Calculate instantaneous gallons per second
    float gallons_per_sec = (maf_gps * dt_sec) / GRAMS_AIR_PER_GAL_FUEL;
    
    // Accumulate trip distance and gallons
    float miles_travelled = (speed_mph * (dt_sec / 3600.0f));
    g_fuel_coach.trip_distance_miles += miles_travelled;
    g_fuel_coach.trip_gallons += gallons_per_sec;

    // Instantaneous MPG calculation
    if (gallons_per_sec > 0.000001f && speed_mph > 1.0f) {
        float inst_gph = (maf_gps * 3600.0f) / GRAMS_AIR_PER_GAL_FUEL;
        float cur_mpg = speed_mph / inst_gph;
        if (cur_mpg > 99.9f) cur_mpg = 99.9f;
        g_fuel_coach.instant_mpg = g_fuel_coach.instant_mpg * 0.9f + cur_mpg * 0.1f;
    } else if (speed_mph <= 1.0f) {
        g_fuel_coach.instant_mpg = 0.0f;
    }

    // Average Trip MPG
    if (g_fuel_coach.trip_gallons > 0.001f) {
        g_fuel_coach.avg_trip_mpg = g_fuel_coach.trip_distance_miles / g_fuel_coach.trip_gallons;
    }

    // Trip cost calculations
    g_fuel_coach.trip_fuel_cost = g_fuel_coach.trip_gallons * g_fuel_coach.gas_price_per_gal;
    if (g_fuel_coach.trip_distance_miles > 0.05f) {
        g_fuel_coach.cost_per_mile = g_fuel_coach.trip_fuel_cost / g_fuel_coach.trip_distance_miles;
    }

    // ----------------------------------------------------
    // Hypermiling Guy Coach Mood & Tip Logic
    // ----------------------------------------------------
    if (!g_fuel_coach.coach_enabled) return;

    g_fuel_coach.coach_anim_phase += dt_sec * 3.0f;
    if (g_fuel_coach.coach_anim_phase > 6.28318f) g_fuel_coach.coach_anim_phase -= 6.28318f;

    // Evaluate driver behavior
    if (rpm > 5200.0f || throttle_pct > 80.0f) {
        g_fuel_coach.mood = COACH_MOOD_SHOCKED;
        g_fuel_coach.eco_score = (g_fuel_coach.eco_score > 5) ? (g_fuel_coach.eco_score - 2) : 5;
    } else if (throttle_pct > 50.0f || (speed_mph < 20.0f && throttle_pct > 40.0f)) {
        g_fuel_coach.mood = COACH_MOOD_FROWNING;
        g_fuel_coach.eco_score = (g_fuel_coach.eco_score > 10) ? (g_fuel_coach.eco_score - 1) : 10;
    } else if ((throttle_pct < 15.0f && speed_mph > 35.0f) || g_fuel_coach.instant_mpg > 28.0f) {
        g_fuel_coach.mood = COACH_MOOD_HAPPY;
        g_fuel_coach.eco_score = (g_fuel_coach.eco_score < 99) ? (g_fuel_coach.eco_score + 1) : 99;
    } else {
        g_fuel_coach.mood = COACH_MOOD_NEUTRAL;
    }

    // Update coach tip periodically (every 5 seconds)
    g_fuel_coach.tip_timer++;
    if (g_fuel_coach.tip_timer % 250 == 0) {
        int idx = (g_fuel_coach.tip_timer / 250) % 4;
        if (g_fuel_coach.mood == COACH_MOOD_HAPPY) {
            strncpy(g_fuel_coach.coach_tip, s_eco_tips_good[idx % 4], 63);
        } else if (g_fuel_coach.mood == COACH_MOOD_NEUTRAL) {
            strncpy(g_fuel_coach.coach_tip, s_eco_tips_neutral[idx % 3], 63);
        } else {
            strncpy(g_fuel_coach.coach_tip, s_eco_tips_bad[idx % 4], 63);
        }
        g_fuel_coach.coach_tip[63] = '\0';
    }
}
