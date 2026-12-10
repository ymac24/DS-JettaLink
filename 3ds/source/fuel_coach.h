#ifndef FUEL_COACH_H
#define FUEL_COACH_H

#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Hypermiling Guy Coach Mood
typedef enum {
    COACH_MOOD_HAPPY = 0,    // Smooth driving, high MPG, coasting
    COACH_MOOD_NEUTRAL = 1,  // Normal cruising
    COACH_MOOD_FROWNING = 2, // Hard acceleration, heavy braking
    COACH_MOOD_SHOCKED = 3   // Redline revs, floor throttle
} coach_mood_t;

typedef struct {
    // Master Coach Toggle (MUST default to FALSE per user specification)
    bool coach_enabled;

    // Fuel Pricing
    float gas_price_per_gal;     // Stored price (e.g. $3.89/gal Premium 91/93)
    bool  price_updated_online;  // Flag if updated via Wi-Fi hotspot
    char  price_area_str[32];    // E.g. "Local Area (91/93 Prem)"

    // Live Metrics
    float instant_mpg;
    float avg_trip_mpg;
    float trip_gallons;
    float trip_fuel_cost;
    float cost_per_mile;
    float trip_distance_miles;

    // Hypermiling Guy Character State
    coach_mood_t mood;
    char coach_tip[64];
    uint32_t tip_timer;
    float coach_anim_phase;      // 0.0f - 1.0f for bobbing/talking animation
    int eco_score;               // 0 - 100 rating
} fuel_coach_state_t;

void fuel_coach_init(void);
void fuel_coach_cleanup(void);
void fuel_coach_update(float speed_mph, float maf_gps, float throttle_pct, float rpm, float dt_sec);

// Controls
void fuel_coach_toggle(void);
void fuel_coach_set_enabled(bool enabled);
void fuel_coach_adjust_price(float delta); // +/- $0.05
void fuel_coach_reset_trip(void);
int  fuel_coach_update_price_wifi(void);   // Hotspot OTA gas price fetch

const fuel_coach_state_t* fuel_coach_get_state(void);

extern fuel_coach_state_t g_fuel_coach;

#ifdef __cplusplus
}
#endif

#endif // FUEL_COACH_H
