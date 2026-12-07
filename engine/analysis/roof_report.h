#ifndef ROOF_REPORT_H
#define ROOF_REPORT_H

#include "rtheader.h"
#include "analysis/analysis_grid.h"
#include "analysis/solar_yield.h"
#include "city/buildings.h"
#include "terrain/dem.h"

#include <algorithm>
#include <map>
#include <string>
#include <vector>


// A solar estimate per building, from the analysis cells that landed on its roof.
//
// Areas come from the building's exact outline; the cells say what fraction of that roof is
// worth covering (solar access at or above a threshold) and how much energy those parts get.
// A building split into OSM building:parts is reported once, under its outline's id, because
// that is one roof to one customer.

struct roof_settings {
    double usable_access     = 0.80;  // Cells with at least this solar access count as usable
    double coverage          = 0.70;  // Share of the usable area panels actually cover: walkways,
                                      // edge setbacks, and on flat roofs the gaps between rows
    double efficiency        = 0.20;  // Panel efficiency: kW of peak power per m^2 of panel
    double performance_ratio = 0.80;  // Losses from heat, wiring, inverter and soiling
};

struct roof_summary {
    int64_t osm_id = 0;          // The building (its outline's id, for one built from parts)
    bool    osm_relation = false;  // A relation's id rather than a way's
    int     parts = 0;           // Building pieces in the scene
    double  lat = 0, lon = 0;    // Roughly the middle of the roof
    double  height_m = 0;        // The tallest part
    height_source height_from = height_source::tagged;  // The least certain part's source
    bool    clipped = false;     // Cut off at the edge of the area: the numbers cover part of it
    bool    heritage = false;    // Any part listed or protected
    roof_kind roof = roof_kind::unknown;  // Pitched if any part is tagged so

    int     cells = 0;           // Analysis cells on the roof (0: too small for the grid)
    double  roof_m2 = 0;         // Roof area from the outline (flat roofs: the footprint)
    double  usable_m2 = 0;       // ... with solar access at or above the threshold
    double  solar_access = 0;    // Mean over the roof, 0..1
    double  roof_kwh_m2 = 0;     // Mean yearly energy on the roof, kWh/m^2
    double  usable_kwh_m2 = 0;   // Mean over the usable part only
    double  peak_kw = 0;         // Panel power that fits: usable area x coverage x efficiency
    double  annual_kwh = 0;      // Yearly electricity: peak_kw x usable_kwh_m2 x performance ratio
};

inline std::vector<roof_summary> roof_report(const analysis_grid& grid, const solar_maps& maps,
                                             const city_buildings& city, const geo_region& region,
                                             const roof_settings& settings = {}) {
    // Which report row each building piece adds to.
    std::map<int64_t, size_t> row_of;
    std::vector<roof_summary> rows;
    std::vector<size_t> piece_row(city.buildings.size());
    std::vector<point3> centre_sum;
    for (size_t b = 0; b < city.buildings.size(); b++) {
        const building_info& info = city.buildings[b];
        const int64_t id = info.parent_osm_id ? info.parent_osm_id : info.osm_id;
        const bool relation = info.parent_osm_id ? info.parent_relation : info.osm_relation;
        // Ways and relations are numbered separately, so the kind is part of the key.
        auto [it, added] = row_of.emplace(2 * id + (relation ? 1 : 0), rows.size());
        if (added) {
            rows.emplace_back();
            rows.back().osm_id = id;
            rows.back().osm_relation = relation;
            centre_sum.emplace_back(0, 0, 0);
        }
        roof_summary& row = rows[it->second];
        piece_row[b] = it->second;
        row.parts++;
        row.roof_m2 += info.footprint_m2;
        row.height_m = std::fmax(row.height_m, info.height_m);
        if (int(info.height_from) > int(row.height_from)) row.height_from = info.height_from;
        row.clipped = row.clipped || info.clipped;
        row.heritage = row.heritage || info.heritage;
        if (info.roof == roof_kind::pitched || (info.roof == roof_kind::flat && row.roof == roof_kind::unknown))
            row.roof = info.roof;
        centre_sum[it->second] += info.centre * info.footprint_m2;
    }

    // Add up the cells on each roof. Cells on walls (where a dropped ray grazed one) are left
    // out by their normal.
    std::vector<int> usable_cells(rows.size(), 0);
    std::vector<double> access_sum(rows.size(), 0), energy_sum(rows.size(), 0),
                        usable_energy_sum(rows.size(), 0);
    for (int y = 0; y < grid.height(); y++) {
        for (int x = 0; x < grid.width(); x++) {
            const int object = grid.object(x, y);
            if (!grid.valid(x, y) || object < 0 || size_t(object) >= piece_row.size()) continue;
            if (grid.normal(x, y).y() < 0.9) continue;
            const double access = maps.access.at(x, y), energy = maps.global.at(x, y);
            if (std::isnan(access) || std::isnan(energy)) continue;
            const size_t r = piece_row[size_t(object)];
            rows[r].cells++;
            access_sum[r] += access;
            energy_sum[r] += energy;
            if (access >= settings.usable_access) {
                usable_cells[r]++;
                usable_energy_sum[r] += energy;
            }
        }
    }

    for (size_t r = 0; r < rows.size(); r++) {
        roof_summary& row = rows[r];
        const point3 c = row.roof_m2 > 0 ? centre_sum[r] / row.roof_m2 : point3(0, 0, 0);
        region.offset(1000 * c.x(), -1000 * c.z(), row.lat, row.lon);  // World km; north is -z
        if (row.cells == 0) continue;
        row.solar_access = access_sum[r] / row.cells;
        row.roof_kwh_m2 = energy_sum[r] / row.cells;
        row.usable_m2 = row.roof_m2 * usable_cells[r] / row.cells;
        row.usable_kwh_m2 = usable_cells[r] ? usable_energy_sum[r] / usable_cells[r] : 0;
        row.peak_kw = row.usable_m2 * settings.coverage * settings.efficiency;
        row.annual_kwh = row.peak_kw * row.usable_kwh_m2 * settings.performance_ratio;
    }

    std::sort(rows.begin(), rows.end(), [](const roof_summary& a, const roof_summary& b) {
        return a.annual_kwh > b.annual_kwh;
    });
    return rows;
}

// What a reader should know before trusting a row, in a few words: things the data says that
// the flat-roof, measured-height model can't capture. Empty when there is nothing to add.
inline std::string roof_notes(const roof_summary& r) {
    std::string notes;
    auto add = [&](const char* s) {
        if (!notes.empty()) notes += "; ";
        notes += s;
    };
    if (r.heritage) add("heritage-listed");
    if (r.roof == roof_kind::pitched) add("pitched roof, modelled flat");
    if (r.height_from == height_source::guessed) add("height guessed");
    if (r.clipped) add("cut off at the edge of the area");
    if (r.cells == 0) add("too small for the analysis grid");
    return notes;
}

#endif
