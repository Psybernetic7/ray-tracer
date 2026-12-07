#ifndef CITIES_H
#define CITIES_H

#include <cstring>


// City blocks with buildings, the street-scale counterpart of places.h. Each is a square a few
// hundred metres across. Its buildings (an Overpass response, data/cities/<name>.json) and its
// ground (a Terrarium crop, data/cities/<name>.png) are bundled, so cities render and analyze
// offline and in CI. Building data (c) OpenStreetMap contributors, ODbL.
//
// Each also carries its measured climate: mean monthly global and diffuse irradiation on level
// ground in kWh/m^2, from the EU's PVGIS (re.jrc.ec.europa.eu, MRcalc), so its solar estimates
// are calibrated to real, cloudy years instead of an always-clear sky.

struct city {
    const char* name;   // What --city takes
    const char* label;  // For printing
    double lat, lon;    // Centre, degrees north and east
    double extent_km;   // Side of the square
    double ghi[12];     // Global horizontal irradiation per month, kWh/m^2
    double dhi[12];     // ... its diffuse part
    const char* climate_source;
};

inline constexpr city known_cities[] = {
    // Vienna's Innere Stadt round St. Stephen's Cathedral (its south tower is 136 m), in
    // lanes of six-storey blocks. Nearly every building has a measured height, from the
    // city's own survey.
    {"vienna", "Innere Stadt, Vienna", 48.2085, 16.3721, 0.4,
     {32.5, 55.7, 96.9, 148.6, 161.9, 182.1, 187.5, 167.0, 115.6, 66.3, 37.6, 29.0},
     {20.0, 27.9, 46.8, 59.3, 74.5, 78.4, 79.0, 66.8, 51.1, 36.1, 21.7, 17.5},
     "PVGIS-SARAH2, 2015-2020 mean"},
    // Midtown Manhattan around 34th Street: towers casting shadows hundreds of metres long.
    {"manhattan", "Midtown Manhattan, New York", 40.7505, -73.9860, 0.5,
     {55.6, 70.1, 110.8, 150.4, 172.5, 181.1, 190.4, 170.0, 125.2, 91.2, 64.7, 45.1},
     {26.9, 33.5, 50.1, 62.4, 76.4, 81.8, 80.7, 67.9, 47.0, 38.0, 27.0, 22.8},
     "PVGIS-NSRDB, 2010-2015 mean"},
    // Russian Hill, San Francisco: steep streets, so terrain and buildings shade together.
    {"sf-russian-hill", "Russian Hill, San Francisco", 37.8010, -122.4190, 0.5,
     {78.4, 95.2, 140.8, 191.2, 221.0, 231.4, 217.3, 197.2, 156.6, 127.5, 85.5, 64.5},
     {25.6, 30.2, 47.3, 50.7, 59.1, 51.4, 57.1, 51.2, 36.6, 32.7, 24.9, 23.5},
     "PVGIS-NSRDB, 2010-2015 mean"},
};

inline const city* find_city(const char* name) {
    for (const city& c : known_cities)
        if (std::strcmp(c.name, name) == 0) return &c;
    return nullptr;
}

// One line of credit for the building data, to show wherever buildings are.
inline constexpr const char* osm_attribution = "Buildings (c) OpenStreetMap contributors, ODbL";

// And for the climate data.
inline constexpr const char* pvgis_attribution =
    "Climate: PVGIS (c) European Union, 2001-2026, re.jrc.ec.europa.eu/pvg_tools";

#endif
