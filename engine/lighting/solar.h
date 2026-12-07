#ifndef SOLAR_H
#define SOLAR_H

#include "rtheader.h"


// Where the sun is in the sky, for a latitude, a day of the year and a time of day.
struct solar_position {
    vec3   direction;  // Unit vector toward the sun: y up, north at -z, east at +x
    double elevation;  // Degrees above the horizon; negative at night
    double azimuth;    // Compass degrees: 0 north, 90 east, 180 south, 270 west
};

// NOAA's general solar position equations (the Fourier-series fits for the sun's declination and
// the equation of time, from Spencer 1971). Accurate to well under a degree, which is far finer
// than any terrain analysis here needs, and cheap enough to evaluate thousands of times.
//
// latitude_degrees: positive north. day_of_year: 1 for 1 January, fractions allowed.
// solar_hour: local mean solar time, i.e. clock time at a longitude that sits on its time zone's
// meridian, without daylight saving. Analysis integrates over whole days, so where a site sits
// inside its time zone shifts its clock but never its sun-hours.
inline solar_position sun_position(double latitude_degrees, double day_of_year, double solar_hour) {
    // The year as an angle, so the series below are periodic in it.
    const double gamma = 2*pi/365 * (day_of_year - 1 + (solar_hour - 12) / 24);

    // How far solar noon drifts from clock noon through the year, in minutes (about +/-16).
    const double equation_of_time = 229.18 * (0.000075 + 0.001868*std::cos(gamma)
        - 0.032077*std::sin(gamma) - 0.014615*std::cos(2*gamma) - 0.040849*std::sin(2*gamma));

    // The sun's latitude on the celestial sphere: +23.44 degrees at the June solstice.
    const double declination = 0.006918 - 0.399912*std::cos(gamma) + 0.070257*std::sin(gamma)
        - 0.006758*std::cos(2*gamma) + 0.000907*std::sin(2*gamma)
        - 0.002697*std::cos(3*gamma) + 0.00148*std::sin(3*gamma);

    // Hour angle: how far the earth has turned past solar noon, 15 degrees per hour.
    const double true_solar_minutes = solar_hour * 60 + equation_of_time;
    const double hour_angle = degrees_to_radians(true_solar_minutes / 4 - 180);

    // The sun's direction in local east/north/up coordinates. Working with the vector instead
    // of the textbook zenith and azimuth formulas avoids their acos quadrant fix-ups.
    const double lat = degrees_to_radians(latitude_degrees);
    const double east  = -std::cos(declination) * std::sin(hour_angle);
    const double north = std::cos(lat)*std::sin(declination)
                       - std::sin(lat)*std::cos(declination)*std::cos(hour_angle);
    const double up    = std::sin(lat)*std::sin(declination)
                       + std::cos(lat)*std::cos(declination)*std::cos(hour_angle);

    solar_position pos;
    pos.direction = unit_vector(vec3(east, up, -north));
    pos.elevation = std::asin(std::fmin(std::fmax(up, -1.0), 1.0)) * 180 / pi;
    pos.azimuth   = std::atan2(east, north) * 180 / pi;
    if (pos.azimuth < 0)
        pos.azimuth += 360;
    return pos;
}

// Sunrise and sunset in local solar hours for a day, found by stepping through the day a minute
// at a time (1,440 evaluations, nothing next to a render). Returns false if the sun never rises
// (polar night); in polar day the sun never sets and the whole day, 0 to 24, comes back.
inline bool sunrise_sunset(double latitude_degrees, double day_of_year, double& sunrise, double& sunset) {
    constexpr int steps = 24 * 60;
    sunrise = sunset = -1;
    bool was_up = sun_position(latitude_degrees, day_of_year, 0).elevation > 0;
    if (was_up) sunrise = 0;
    for (int k = 1; k <= steps; k++) {
        const double hour = 24.0 * k / steps;
        const bool up = sun_position(latitude_degrees, day_of_year, hour).elevation > 0;
        if (up && !was_up && sunrise < 0) sunrise = hour;
        if (!up && was_up) sunset = hour;
        was_up = up;
    }
    if (sunrise < 0) return false;
    if (sunset < sunrise) sunset = 24;
    return true;
}

// Clear-sky direct normal irradiance in kW/m^2: sunlight arriving straight from the sun's disk,
// on a surface facing it. Meinel's model (1976) attenuates the solar constant by the air mass,
// with the air mass from Kasten and Young (1989) so it stays finite down at the horizon. It
// ignores cloud and diffuse sky light, which makes it an upper bound, but a consistent one for
// comparing one slope with another.
inline double clear_sky_dni(double elevation_degrees) {
    if (elevation_degrees <= 0)
        return 0;
    const double zenith = 90 - elevation_degrees;
    const double air_mass = 1 / (std::cos(degrees_to_radians(zenith))
                                 + 0.50572 * std::pow(96.07995 - zenith, -1.6364));
    return 1.353 * std::pow(0.7, std::pow(air_mass, 0.678));
}

// Clear-sky diffuse horizontal irradiance in kW/m^2: the light scattered out of the beam by the
// atmosphere, arriving from the whole sky dome onto a level surface. Liu and Jordan (1960) found
// that the sky's diffuse transmittance falls as its direct transmittance rises:
//     tau_d = 0.271 - 0.294 * tau_b,  where tau_b = DNI / solar constant,
// and the diffuse light on a level surface is the solar constant * sin(elevation) * tau_d.
// About 0.08 kW/m^2 with a high sun: on the low side of measured clear skies, which keeps the
// estimate conservative. Clouds, which raise diffuse light while they cut the beam, are not
// modelled here.
inline double clear_sky_dhi(double elevation_degrees) {
    if (elevation_degrees <= 0)
        return 0;
    constexpr double solar_constant = 1.353;
    const double tau_b = clear_sky_dni(elevation_degrees) / solar_constant;
    const double tau_d = std::fmax(0.0, 0.271 - 0.294 * tau_b);
    return solar_constant * std::sin(degrees_to_radians(elevation_degrees)) * tau_d;
}

#endif
