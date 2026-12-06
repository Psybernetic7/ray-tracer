#ifndef CITIES_H
#define CITIES_H

#include <cstring>


// City blocks with buildings, the street-scale counterpart of places.h. Each is a square a few
// hundred metres across. Its buildings (an Overpass response, data/cities/<name>.json) and its
// ground (a Terrarium crop, data/cities/<name>.png) are bundled, so cities render and analyze
// offline and in CI. Building data (c) OpenStreetMap contributors, ODbL.

struct city {
    const char* name;   // What --city takes
    const char* label;  // For printing
    double lat, lon;    // Centre, degrees north and east
    double extent_km;   // Side of the square
};

inline constexpr city known_cities[] = {
    // Vienna's Innere Stadt round St. Stephen's Cathedral (its south tower is 136 m), in
    // lanes of six-storey blocks. Nearly every building has a measured height, from the
    // city's own survey.
    {"vienna",          "Innere Stadt, Vienna",         48.2085,   16.3721, 0.4},
    // Midtown Manhattan around 34th Street: towers casting shadows hundreds of metres long.
    {"manhattan",       "Midtown Manhattan, New York",  40.7505,  -73.9860, 0.5},
    // Russian Hill, San Francisco: steep streets, so terrain and buildings shade together.
    {"sf-russian-hill", "Russian Hill, San Francisco",  37.8010, -122.4190, 0.5},
};

inline const city* find_city(const char* name) {
    for (const city& c : known_cities)
        if (std::strcmp(c.name, name) == 0) return &c;
    return nullptr;
}

// One line of credit for the building data, to show wherever buildings are.
inline constexpr const char* osm_attribution = "Buildings (c) OpenStreetMap contributors, ODbL";

#endif
