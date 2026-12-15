#pragma once

/**
 *  @file sun_position.h
 *
 *  @brief SKY-6a: where the sun stands in EV's sky for a place on Earth, a date and a clock time. Simple solar model:
 *  declination + hour angle, no equation of time (solar noon can be off by up to ~16 minutes). Explained on the SKY-6
 *  topic board (Patroni, SKY course hub).
 *
 *  Sun (systems/sun.h) reads the PC's clock once at startup (ReadPcClock) and, while "Sun from time of day" is on
 *  (Light Parameters panel), turns the time into the sun's direction every frame (SunDirectionFromTimeOfDay). Moved
 *  from OceanRenderer into EV-Engine in refactor step 4, unchanged.
 */

#include <DirectXMath.h>

// A place + a moment. Angles in degrees, like the panel shows them.
struct TimeOfDay
{
    float latitudeDegrees = 52.0f;  // φ: north positive (52 = the middle of the Netherlands)
    float longitudeDegrees = 5.0f;  // λ: east positive
    int   dayOfYear = 171;          // N: 0 = January 1 (171 = June 21 in a normal year)
    float clockHours = 12.0f;       // local clock time, 0..24 (13.5 = 13:30)
    float utcOffsetHours = 2.0f;    // the clock's offset from UTC, summer time included (Netherlands: +1 winter, +2 summer)
};

// The sun's declination δ in degrees for day N (−23.44 at the December solstice, +23.44 at the June one).
float SunDeclinationDegrees(int dayOfYear);

// The hour angle h in degrees: 0 at solar noon, negative in the morning, 15° per hour.
float SolarHourAngleDegrees(const TimeOfDay& time);

// The unit vector from the ground towards the sun in EV's world: +x east, +y up,
// +z north. y < 0 = the sun is below the horizon (night).
DirectX::XMFLOAT3 SunDirectionFromTimeOfDay(const TimeOfDay& time);

// Fills dayOfYear, clockHours and utcOffsetHours from the PC's clock and time zone (latitude/longitude stay as they are).
void ReadPcClock(TimeOfDay& time);
