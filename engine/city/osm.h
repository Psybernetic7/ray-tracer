#ifndef OSM_H
#define OSM_H

#include "city/buildings.h"
#include "city/json.h"
#include "terrain/dem.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>


// OpenStreetMap buildings from an Overpass API response (JSON, `out geom`, so every way carries
// its own coordinates and no node lookup is needed). Parsing happens in the engine from text, so
// the command line (which downloads with curl) and the browser (which uses fetch) share it.
//
// Heights follow the usual OSM 3D conventions ("Simple 3D Buildings"):
//   height=*            metres, or feet with ' or ft
//   building:levels=*   storeys above ground, plus roof:levels=* for storeys in the roof
//   neither             a default by building type
// Where a building outline has building:part pieces inside it, the parts carry the real shape
// and heights, so the outline itself is dropped.

constexpr double osm_storey_m = 3.0;  // A typical storey, floor to floor

// The Overpass QL query for every building and building part in the region's square.
inline std::string overpass_query(const geo_region& region) {
    double south, west, north, east;
    region.offset(-0.5 * region.extent_m, -0.5 * region.extent_m, south, west);
    region.offset( 0.5 * region.extent_m,  0.5 * region.extent_m, north, east);
    // The east edge's longitude depends on latitude; widen to the larger of the two.
    double lat2, lon2;
    region.offset(0.5 * region.extent_m, -0.5 * region.extent_m, lat2, lon2);
    east = std::fmax(east, lon2);
    region.offset(-0.5 * region.extent_m, 0.5 * region.extent_m, lat2, lon2);
    west = std::fmin(west, lon2);

    char bbox[160];
    std::snprintf(bbox, sizeof bbox, "(%.6f,%.6f,%.6f,%.6f)", south, west, north, east);
    const std::string b = bbox;
    return "[out:json][timeout:60];("
           "way[\"building\"]" + b + ";"
           "relation[\"building\"][\"type\"=\"multipolygon\"]" + b + ";"
           "way[\"building:part\"]" + b + ";"
           "relation[\"building:part\"][\"type\"=\"multipolygon\"]" + b + ";"
           ");out geom;";
}

namespace osm_detail {

// The leading number of a tag value ("12", "12.5 m", "3;4", "12,5"), or false if none.
inline bool leading_number(const std::string& s, double& out) {
    size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) i++;
    std::string digits;
    bool seen_digit = false, seen_point = false;
    for (; i < s.size(); i++) {
        const char c = s[i];
        if (c >= '0' && c <= '9') { digits += c; seen_digit = true; }
        else if ((c == '.' || c == ',') && !seen_point && seen_digit) { digits += '.'; seen_point = true; }
        else break;
    }
    if (!seen_digit) return false;
    out = std::strtod(digits.c_str(), nullptr);
    return true;
}

// A length tag in metres. Feet are recognised by ' or "ft"; anything else is metres.
inline bool parse_length(const std::string& s, double& metres) {
    double v;
    if (!leading_number(s, v)) return false;
    const bool feet = s.find('\'') != std::string::npos || s.find("ft") != std::string::npos;
    metres = feet ? v * 0.3048 : v;
    return true;
}

// A default height when the data has nothing: small sheds, houses, and everything else.
inline double default_height(const std::string& building) {
    if (building == "garage" || building == "garages" || building == "shed" ||
        building == "carport" || building == "hut" || building == "kiosk" || building == "roof")
        return 3.0;
    if (building == "house" || building == "detached" || building == "semidetached_house" ||
        building == "terrace" || building == "bungalow" || building == "cabin" ||
        building == "farm_auxiliary")
        return 6.0;
    return 9.0;
}

inline bool read_ring(const json_value* geometry, std::vector<geo_point>& ring) {
    ring.clear();
    if (!geometry || !geometry->is_array()) return false;
    for (const json_value& node : geometry->items()) {
        if (!node.is_object()) return false;  // A node outside a clipped query: ring unusable
        const json_value* lat = node.find("lat");
        const json_value* lon = node.find("lon");
        if (!lat || !lon || !lat->is_number() || !lon->is_number()) return false;
        ring.push_back({lat->as_number(), lon->as_number()});
    }
    return ring.size() >= 2;  // A ring, or a piece of one in a multipolygon
}

inline bool same_point(const geo_point& a, const geo_point& b) {
    return a.lat == b.lat && a.lon == b.lon;
}

inline bool closed(const std::vector<geo_point>& ring) {
    return ring.size() >= 4 && same_point(ring.front(), ring.back());
}

// Multipolygon members are often split into several ways; join them end to end into closed
// rings. Pieces that never close are dropped.
inline std::vector<std::vector<geo_point>> assemble_rings(std::vector<std::vector<geo_point>> pieces) {
    std::vector<std::vector<geo_point>> rings;
    while (!pieces.empty()) {
        std::vector<geo_point> ring = std::move(pieces.back());
        pieces.pop_back();
        bool grew = true;
        while (!closed(ring) && grew) {
            grew = false;
            for (size_t i = 0; i < pieces.size(); i++) {
                std::vector<geo_point>& p = pieces[i];
                if (same_point(p.front(), ring.back())) {
                    ring.insert(ring.end(), p.begin() + 1, p.end());
                } else if (same_point(p.back(), ring.back())) {
                    ring.insert(ring.end(), p.rbegin() + 1, p.rend());
                } else {
                    continue;
                }
                pieces.erase(pieces.begin() + std::ptrdiff_t(i));
                grew = true;
                break;
            }
        }
        if (closed(ring)) rings.push_back(std::move(ring));
    }
    return rings;
}

// Even-odd point in polygon, treating latitude/longitude as flat (fine at building scale).
inline bool contains(const std::vector<geo_point>& ring, const geo_point& p) {
    bool inside = false;
    for (size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
        const geo_point& a = ring[i];
        const geo_point& b = ring[j];
        if ((a.lat > p.lat) != (b.lat > p.lat) &&
            p.lon < (b.lon - a.lon) * (p.lat - a.lat) / (b.lat - a.lat) + a.lon)
            inside = !inside;
    }
    return inside;
}

inline geo_point ring_centroid(const std::vector<geo_point>& ring) {
    // Area-weighted, so an L-shaped part's centre falls inside it more often than a vertex mean.
    double a2 = 0, cx = 0, cy = 0;
    for (size_t i = 0, n = ring.size(); i < n; i++) {
        const geo_point& p = ring[i];
        const geo_point& q = ring[(i + 1) % n];
        const double cross = p.lon * q.lat - q.lon * p.lat;
        a2 += cross;
        cx += (p.lon + q.lon) * cross;
        cy += (p.lat + q.lat) * cross;
    }
    if (std::fabs(a2) < 1e-18) return ring.front();
    return {cy / (3 * a2), cx / (3 * a2)};
}

}  // namespace osm_detail

struct osm_buildings {
    std::vector<building_footprint> footprints;
    int outlines_replaced_by_parts = 0;  // Outlines dropped because building:parts fill them
    int unusable = 0;                    // Unclosed rings, missing geometry, underground
    std::string error;                   // Set when the text isn't an Overpass response
};

// Reads an Overpass JSON response into footprints. Returns false (with `error`) only when the
// text is not a usable response at all; individual broken buildings are counted and skipped.
inline bool parse_overpass_buildings(const std::string& text, osm_buildings& out) {
    using namespace osm_detail;
    out = osm_buildings();

    json_value doc;
    size_t error_at = 0;
    if (!json_value::parse(text, doc, &error_at)) {
        out.error = "not valid JSON (at byte " + std::to_string(error_at) + ")";
        return false;
    }
    const json_value* elements = doc.find("elements");
    if (!elements || !elements->is_array()) {
        // Overpass reports overload and timeouts in a "remark" with an empty result.
        const std::string remark = doc.string_or("remark");
        out.error = remark.empty() ? "no \"elements\" array in the response" : remark;
        return false;
    }

    struct candidate {
        building_footprint fp;
        bool is_part = false;
    };
    std::vector<candidate> found;

    for (const json_value& e : elements->items()) {
        if (!e.is_object()) continue;
        const json_value* tags = e.find("tags");
        if (!tags || !tags->is_object()) continue;

        const std::string building = tags->string_or("building");
        const std::string part = tags->string_or("building:part");
        const bool is_part = building.empty() && !part.empty();
        if ((building.empty() || building == "no") && (part.empty() || part == "no")) continue;
        if (tags->string_or("location") == "underground") { out.unusable++; continue; }

        // Rings: a way is one closed ring; a relation joins its outer and inner members.
        std::vector<std::vector<geo_point>> outers, inners;
        const std::string type = e.string_or("type");
        if (type == "way") {
            std::vector<geo_point> ring;
            if (read_ring(e.find("geometry"), ring) && closed(ring)) outers.push_back(ring);
        } else if (type == "relation") {
            std::vector<std::vector<geo_point>> outer_pieces, inner_pieces;
            const json_value* members = e.find("members");
            if (members && members->is_array()) {
                for (const json_value& m : members->items()) {
                    if (!m.is_object() || m.string_or("type") != "way") continue;
                    std::vector<geo_point> piece;
                    if (!read_ring(m.find("geometry"), piece)) continue;
                    (m.string_or("role") == "inner" ? inner_pieces : outer_pieces).push_back(piece);
                }
            }
            outers = assemble_rings(std::move(outer_pieces));
            inners = assemble_rings(std::move(inner_pieces));
        }
        if (outers.empty()) { out.unusable++; continue; }

        // Height, by the Simple 3D Buildings rules.
        building_footprint base;
        base.osm_id = int64_t(e.number_or("id", 0));
        base.osm_relation = type == "relation";
        double metres, levels, roof_levels = 0;
        if (parse_length(tags->string_or("height"), metres) && metres > 0) {
            base.height_m = metres;
            base.height_from = height_source::tagged;
        } else if (leading_number(tags->string_or("building:levels"), levels) && levels > 0) {
            leading_number(tags->string_or("roof:levels"), roof_levels);
            base.height_m = (levels + roof_levels) * osm_storey_m;
            base.height_from = height_source::levels;
        } else {
            base.height_m = default_height(is_part ? part : building);
            base.height_from = height_source::guessed;
        }
        const std::string shape = tags->string_or("roof:shape");
        if (!shape.empty()) base.roof = shape == "flat" ? roof_kind::flat : roof_kind::pitched;
        const std::string heritage = tags->string_or("heritage");
        base.heritage = (!heritage.empty() && heritage != "no") ||
                        tags->string_or("listed_status").size() > 0;

        // Each outer ring becomes a footprint, taking the inner rings that lie inside it.
        for (auto& outer : outers) {
            candidate c;
            c.fp = base;
            c.fp.outer = outer;
            for (const auto& inner : inners)
                if (contains(outer, inner.front())) c.fp.holes.push_back(inner);
            c.is_part = is_part;
            found.push_back(std::move(c));
        }
    }

    // Outlines that building:parts fill in are drawn by their parts instead. Each part is
    // linked to the outline around it, so a report can add a building's parts back together,
    // and inherits what the outline says about protection (parts rarely repeat it).
    std::vector<char> has_parts(found.size(), 0);
    for (candidate& part : found) {
        if (!part.is_part) continue;
        const geo_point centre = ring_centroid(part.fp.outer);
        for (size_t i = 0; i < found.size(); i++) {
            if (found[i].is_part || !contains(found[i].fp.outer, centre)) continue;
            has_parts[i] = 1;
            part.fp.parent_osm_id = found[i].fp.osm_id;
            part.fp.parent_relation = found[i].fp.osm_relation;
            part.fp.heritage = part.fp.heritage || found[i].fp.heritage;
            break;
        }
    }
    for (size_t i = 0; i < found.size(); i++) {
        if (has_parts[i]) { out.outlines_replaced_by_parts++; continue; }
        out.footprints.push_back(std::move(found[i].fp));
    }
    return true;
}

#endif
