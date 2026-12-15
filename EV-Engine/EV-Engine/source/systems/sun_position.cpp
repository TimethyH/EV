/**
 *  @file sun_position.cpp
 *
 *  @brief SKY-6a: the sun's direction from a place, a date and a clock time (see sun_position.h). Derivation on the
 *  SKY-6 board (Patroni).
 */

#include "systems/sun_position.h"

#include <cmath>
#include <ctime>

using namespace DirectX;

// A cosine over one year, peaking at the June solstice (day 172).
// Source: PVEducation, "Declination Angle" (the same model, written as −23.45° · cos(360/365 · (d + 10))).
float SunDeclinationDegrees(int dayOfYear)
{
    float middle = 0.0;
    float swing = 23.44;
    int peak = 172;
    float value = middle + swing * cos(XM_2PI * static_cast<float>(dayOfYear - peak) / 365);

    return value;
}

// Clock to solar time (undo the UTC offset, add longitude / 15° per hour), then 15° per hour from solar noon.
float SolarHourAngleDegrees(const TimeOfDay& time)
{
    float solarHour = time.clockHours - time.utcOffsetHours + time.longitudeDegrees / 15.0f;
    float angle = 15.0f * (solarHour - 12.0f);
    return angle; 
}

// The sun in the equator frame (E east, M the sky equator's highest point, P towards the pole star), then that frame
// tilted by the latitude into EV's axes.
XMFLOAT3 SunDirectionFromTimeOfDay(const TimeOfDay& time)
{
    float angleHeight = XMConvertToRadians(SunDeclinationDegrees(time.dayOfYear));   
    float angleHours = XMConvertToRadians(SolarHourAngleDegrees(time));            

    float E = -sin(angleHours) * cos(angleHeight);   
    float M = cos(angleHeight) * cos(angleHours);   
    float P = sin(angleHeight);  

    float latitude = XMConvertToRadians(time.latitudeDegrees);

    XMFLOAT3 skyP = XMFLOAT3(0.0f, sin(latitude), cos(latitude));  
    XMFLOAT3 skyM = XMFLOAT3(0.0f, cos(latitude), -sin(latitude)); 

    // sun = E · east + M · skyM + P · skyP, added up slot by slot.
    float x = E;                        
    float y = M * skyM.y + P * skyP.y;  
    float z = M * skyM.z + P * skyP.z;  

    return XMFLOAT3(x, y, z);
}

// The local date + time from the C runtime (localtime_s applies the Windows time zone and summer time), the UTC
// offset as the difference between the local and the UTC clock.
// Source: Microsoft Learn, "localtime_s, _localtime32_s, _localtime64_s" + "gmtime_s, _gmtime32_s, _gmtime64_s"
// (std::tm: tm_yday = days since January 1, 0..365).
void ReadPcClock(TimeOfDay& time)
{
    const std::time_t now = std::time(nullptr);
    std::tm local = {};
    std::tm utc = {};
    localtime_s(&local, &now);
    gmtime_s(&utc, &now);

    time.dayOfYear = local.tm_yday;
    time.clockHours = static_cast<float>(local.tm_hour) + local.tm_min / 60.0f + local.tm_sec / 3600.0f;

    // Local minus UTC in minutes. Near midnight the two clocks sit on different days, so add or remove a day: one
    // day apart normally, or ~365 apart when one of them is already in the next year.
    int minutes = (local.tm_hour - utc.tm_hour) * 60 + (local.tm_min - utc.tm_min);
    const int dayDifference = local.tm_yday - utc.tm_yday;
    if (dayDifference == 1 || dayDifference < -1)
    {
        minutes += 24 * 60; // local is already on the next day
    }
    else if (dayDifference == -1 || dayDifference > 1)
    {
        minutes -= 24 * 60; // local is still on the previous day
    }
    time.utcOffsetHours = minutes / 60.0f;
}
