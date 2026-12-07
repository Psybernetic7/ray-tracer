#include "doctest.h"

#include "rtheader.h"
#include "analysis/analysis_grid.h"
#include "analysis/horizon_map.h"
#include "analysis/solar_yield.h"
#include "city/buildings.h"
#include "geometry/bvh.h"
#include "lighting/solar.h"

#include <cmath>
#include <vector>


// M6: diffuse sky light, panel orientation and solar access.

TEST_CASE("clear-sky diffuse light (Liu-Jordan)") {
    CHECK(clear_sky_dhi(0) == 0);
    CHECK(clear_sky_dhi(-10) == 0);
    // A high sun: tau_b = DNI/1.353, tau_d = 0.271 - 0.294 tau_b, DHI = 1.353 sin(h) tau_d.
    const double tau_b = clear_sky_dni(60) / 1.353;
    CHECK(clear_sky_dhi(60) == doctest::Approx(1.353 * std::sin(pi / 3) * (0.271 - 0.294 * tau_b)));
    CHECK(clear_sky_dhi(60) > 0.06);
    CHECK(clear_sky_dhi(60) < 0.12);
    // Diffuse is a small part of the total under a clear sky with a high sun, a larger part low down.
    CHECK(clear_sky_dhi(60) / (clear_sky_dni(60) * std::sin(pi / 3)) < 0.15);
    CHECK(clear_sky_dhi(10) / (clear_sky_dni(10) * std::sin(pi / 18)) > 0.2);
}

TEST_CASE("panel normals point the way they are tilted") {
    const vec3 level = panel_normal(0, 180);
    CHECK(level.y() == doctest::Approx(1));
    const vec3 south = panel_normal(30, 180);  // Tipped toward the south (+z)
    CHECK(south.y() == doctest::Approx(std::cos(pi / 6)));
    CHECK(south.z() == doctest::Approx(std::sin(pi / 6)));
    CHECK(std::fabs(south.x()) < 1e-12);
    const vec3 east_wall = panel_normal(90, 90);
    CHECK(east_wall.x() == doctest::Approx(1));
}

TEST_CASE("sky view factor: closed-form cases") {
    constexpr int n = 64;
    std::vector<float> open(n, 0.0f);
    CHECK(sky_view_factor(vec3(0, 1, 0), open.data(), n) == doctest::Approx(1).epsilon(1e-9));

    // A uniform skyline h everywhere: cos^2 h.
    std::vector<float> ring(n, 30.0f);
    CHECK(sky_view_factor(vec3(0, 1, 0), ring.data(), n) == doctest::Approx(0.75).epsilon(1e-9));

    // At the foot of an endless wall: half the sky is gone.
    std::vector<float> wall(n, 0.0f);
    for (int d = 0; d < n; d++)
        if (d * 360.0 / n < 180) wall[d] = 90.0f;
    CHECK(sky_view_factor(vec3(0, 1, 0), wall.data(), n) == doctest::Approx(0.5).epsilon(1e-9));

    // Open tilted surfaces: the textbook (1 + cos tilt) / 2, a vertical wall seeing half.
    for (double tilt : {15.0, 30.0, 45.0, 60.0, 90.0}) {
        for (double azimuth : {180.0, 90.0, 37.0}) {
            const double expected = (1 + std::cos(degrees_to_radians(tilt))) / 2;
            CHECK(sky_view_factor(panel_normal(tilt, azimuth), open.data(), n)
                  == doctest::Approx(expected).epsilon(0.005));
        }
    }
}

namespace {

// Flat ground 200 m square with one 20 m block, 30 x 30 m, in the middle; kilometre units.
struct block_scene {
    geo_region region{48.2, 16.37, 200};
    heightfield field{41, 41, 0.2, 0.2};
    hittable_list objects;
    shared_ptr<bvh_node> world;

    block_scene() {
        auto mat = make_shared<lambertian>(color(0.5, 0.5, 0.5));
        objects = field.to_triangles(mat);
        building_footprint fp;
        for (const auto& c : {std::pair{-15.0, -15.0}, {15.0, -15.0}, {15.0, 15.0}, {-15.0, 15.0}}) {
            geo_point g;
            region.offset(c.first, c.second, g.lat, g.lon);
            fp.outer.push_back(g);
        }
        fp.height_m = 20;
        city_buildings city = extrude_buildings({fp}, region, field, 0.001, mat, mat);
        for (const auto& t : city.triangles.objects) objects.add(t);
        world = make_shared<bvh_node>(objects);
    }
};

// The sky view factor by brute force: cosine-weighted random directions over the hemisphere
// above a level point, and the fraction that escape.
double monte_carlo_sky_view(const hittable& world, const point3& origin, int rays) {
    int open = 0;
    for (int k = 0; k < rays; k++) {
        // Cosine-weighted: a uniform point on the disk, lifted onto the hemisphere.
        const double r = std::sqrt((k + 0.5) / rays);
        const double phi = 2 * pi * std::fmod(k * 0.6180339887498949, 1.0);
        const vec3 dir(r * std::cos(phi), std::sqrt(std::fmax(0.0, 1 - r * r)), r * std::sin(phi));
        if (!world.occluded(ray(origin, dir), interval(0, infinity))) open++;
    }
    return double(open) / rays;
}

}  // namespace

TEST_CASE("the horizon map's sky view factor matches rays sent at the sky") {
    block_scene scene;
    analysis_grid grid(*scene.world, 0.2, 0.2, 40, 40);
    horizon_map horizons(grid, *scene.world, 128);

    std::vector<float> skyline(static_cast<size_t>(horizons.directions()));
    int compared = 0;
    for (int y = 2; y < 40; y += 4) {
        for (int x = 2; x < 40; x += 4) {
            if (!grid.valid(x, y)) continue;
            for (int d = 0; d < horizons.directions(); d++)
                skyline[size_t(d)] = float(horizons.elevation(x, y, d));
            const double from_horizons = sky_view_factor(grid.normal(x, y), skyline.data(),
                                                         horizons.directions());
            const double by_rays = monte_carlo_sky_view(*scene.world, grid.origin(x, y), 20000);
            CHECK(from_horizons == doctest::Approx(by_rays).epsilon(0.02));
            compared++;
        }
    }
    CHECK(compared > 50);
}

TEST_CASE("solar maps: open ground, the roof, and the shade north of a building") {
    block_scene scene;
    analysis_grid grid(*scene.world, 0.2, 0.2, 40, 40);
    horizon_map horizons(grid, *scene.world);
    sun_schedule schedule;
    schedule.latitude = 48.2;
    schedule.day_step = 14;
    const auto samples = sun_samples(schedule);

    const solar_maps level = solar_from_horizons(grid, horizons, samples, surface_orientation{});

    // A corner, 70 m from the block: practically open sky.
    CHECK(level.access.at(1, 1) > 0.97);
    CHECK(level.sky_view.at(1, 1) > 0.97);
    // The roof sees everything.
    CHECK(level.access.at(20, 20) == doctest::Approx(1).epsilon(0.002));
    // Just north of the block (north is -z, so smaller y): in its shadow much of the year.
    // Cells are 5 m: row 14 is centred 27.5 m north of the middle, 12.5 m off the 20 m wall, so
    // the sun clears the wall only above 58 degrees, around midsummer noon. But the block is
    // only 30 m wide, and summer mornings and evenings reach round its sides.
    const int nx = 20, ny = 14;
    CHECK(level.access.at(nx, ny) < 0.75);
    // South of it, the sun comes from the open side: little loss.
    CHECK(level.access.at(nx, 25) > 0.85);  // The mirror image, 12.5 m off the south wall

    // The beam part against brute force: one shadow ray per sun position.
    const scalar_map brute = sun_hours_brute_force(grid, *scene.world, samples, sun_quantity::irradiance);
    for (const auto& [x, y] : {std::pair{nx, ny}, {nx, 25}, {1, 1}, {20, 20}, {12, 16}})
        CHECK(level.beam.at(x, y) == doctest::Approx(brute.at(x, y)).epsilon(0.03));

    // The parts add up, and nothing gets more than open sky would give it.
    for (int y = 0; y < 40; y++) {
        for (int x = 0; x < 40; x++) {
            if (!grid.valid(x, y)) continue;
            CHECK(level.global.at(x, y) == doctest::Approx(level.beam.at(x, y) + level.diffuse.at(x, y)));
            CHECK(level.global.at(x, y) <= level.unshaded.at(x, y) * (1 + 1e-9));
        }
    }

    // The yearly total on open level ground in Vienna: about 1,500-1,900 kWh/m^2 under
    // always-clear skies (real, cloudy years measure about 1,200).
    CHECK(level.unshaded.at(20, 20) > 1400);
    CHECK(level.unshaded.at(20, 20) < 2000);

    // Panels tilted toward the equator collect more over a year at this latitude than flat
    // ones; tilted away from it, less.
    surface_orientation south;
    south.panels = true;
    south.tilt = 35;
    south.azimuth = 180;
    surface_orientation north = south;
    north.azimuth = 0;
    const solar_maps tilted = solar_from_horizons(grid, horizons, samples, south);
    const solar_maps wrong = solar_from_horizons(grid, horizons, samples, north);
    CHECK(tilted.unshaded.at(20, 20) > 1.08 * level.unshaded.at(20, 20));
    CHECK(wrong.unshaded.at(20, 20) < 0.8 * level.unshaded.at(20, 20));
    // An open tilted panel sees (1 + cos tilt) / 2 of the sky.
    CHECK(tilted.sky_view.at(20, 20) == doctest::Approx((1 + std::cos(degrees_to_radians(35))) / 2).epsilon(0.01));
}


// --- Per-roof report -------------------------------------------------------------------------

#include "analysis/roof_report.h"

TEST_CASE("roof report: a tall block shades the low roof north of it") {
    const geo_region region{48.2, 16.37, 200};
    heightfield field(41, 41, 0.2, 0.2);
    auto mat = make_shared<lambertian>(color(0.5, 0.5, 0.5));
    hittable_list objects = field.to_triangles(mat);

    auto box = [&](int64_t id, double east, double north, double w, double d, double height) {
        building_footprint fp;
        for (const auto& c : {std::pair{-w/2, -d/2}, {w/2, -d/2}, {w/2, d/2}, {-w/2, d/2}}) {
            geo_point g;
            region.offset(east + c.first, north + c.second, g.lat, g.lon);
            fp.outer.push_back(g);
        }
        fp.height_m = height;
        fp.height_from = id == 2 ? height_source::levels : height_source::tagged;
        fp.osm_id = id;
        return fp;
    };
    // A 40 m tower, 30 x 30 m, south of a 6 m house roof 30 x 20 m that touches its north wall.
    const city_buildings city = extrude_buildings({box(1, 0, 0, 30, 30, 40), box(2, 0, 25, 30, 20, 6)},
                                                  region, field, 0.001, mat, mat);
    for (const auto& t : city.triangles.objects) objects.add(t);
    bvh_node world(objects);

    analysis_grid grid(world, 0.2, 0.2, 80, 80);  // 2.5 m cells
    horizon_map horizons(grid, world);
    sun_schedule schedule;
    schedule.latitude = 48.2;
    schedule.day_step = 14;
    const solar_maps maps = solar_from_horizons(grid, horizons, sun_samples(schedule), surface_orientation{});

    roof_settings settings;
    const std::vector<roof_summary> rows = roof_report(grid, maps, city, region, settings);
    REQUIRE(rows.size() == 2);
    const roof_summary& tower = rows[0];  // Sorted by yearly output, the big open roof first
    const roof_summary& house = rows[1];
    CHECK(tower.osm_id == 1);
    CHECK(house.osm_id == 2);

    CHECK(tower.roof_m2 == doctest::Approx(900).epsilon(0.01));
    CHECK(tower.cells == doctest::Approx(144).epsilon(0.1));  // 30 m / 2.5 m = 12 cells a side
    CHECK(tower.solar_access > 0.99);
    CHECK(tower.usable_m2 == doctest::Approx(900).epsilon(0.01));
    CHECK(tower.height_from == height_source::tagged);
    // The formula: kWp = usable x coverage x efficiency; kWh = kWp x kWh/m^2 x performance ratio.
    CHECK(tower.peak_kw == doctest::Approx(900 * 0.7 * 0.2).epsilon(0.01));
    CHECK(tower.annual_kwh == doctest::Approx(tower.peak_kw * tower.usable_kwh_m2 * 0.8).epsilon(1e-9));

    CHECK(house.roof_m2 == doctest::Approx(600).epsilon(0.01));
    CHECK(house.solar_access < 0.7);               // Under a 40 m wall to its south
    CHECK(house.usable_m2 < 0.5 * house.roof_m2);  // Only its far edge is worth covering
    CHECK(house.roof_kwh_m2 < tower.roof_kwh_m2);
    CHECK(house.height_from == height_source::levels);
    // The middle of the house roof, 25 m north of the centre.
    double lat, lon;
    region.offset(0, 25, lat, lon);
    CHECK(house.lat == doctest::Approx(lat).epsilon(1e-7));
    CHECK(house.lon == doctest::Approx(lon).epsilon(1e-7));
}


// --- Measured climate ------------------------------------------------------------------------

#include "lighting/climate.h"

TEST_CASE("months of the year") {
    CHECK(month_of_day(1) == 0);
    CHECK(month_of_day(31) == 0);
    CHECK(month_of_day(32) == 1);
    CHECK(month_of_day(172) == 5);  // 21 June
    CHECK(month_of_day(365) == 11);
}

TEST_CASE("PVGIS monthly records are averaged over the years") {
    std::string json = "{\"inputs\":{\"meteo_data\":{\"radiation_db\":\"PVGIS-SARAH2\"}},\"outputs\":{\"monthly\":[";
    for (int year = 0; year < 2; year++)
        for (int m = 1; m <= 12; m++)
            json += std::string(year || m > 1 ? "," : "") + "{\"year\":" + std::to_string(2019 + year) +
                    ",\"month\":" + std::to_string(m) + ",\"H(h)_m\":" + std::to_string(100 + 10 * year) +
                    ",\"Kd\":0.5}";
    json += "]}}";
    sky_climate c;
    std::string error;
    REQUIRE(parse_pvgis_monthly(json, c, error));
    CHECK(c.known);
    CHECK(c.ghi[0] == doctest::Approx(105));
    CHECK(c.dhi[11] == doctest::Approx(52.5));
    CHECK(c.yearly_ghi() == doctest::Approx(1260));
    CHECK(c.source == "PVGIS PVGIS-SARAH2");

    CHECK_FALSE(parse_pvgis_monthly("{\"message\":\"endyear: Incorrect value\",\"status\":400}", c, error));
    CHECK(error.find("endyear") != std::string::npos);
    CHECK_FALSE(parse_pvgis_monthly("<html>", c, error));
}

TEST_CASE("calibrated to a climate, open level ground gets exactly the measured light") {
    block_scene scene;
    analysis_grid grid(*scene.world, 0.2, 0.2, 40, 40);
    horizon_map horizons(grid, *scene.world);
    sun_schedule schedule;
    schedule.latitude = 48.2;
    schedule.day_step = 3;  // Every month well sampled
    const auto samples = sun_samples(schedule);

    // Vienna's monthly records (cities.h).
    sky_climate vienna;
    vienna.known = true;
    const double ghi[12] = {32.5, 55.7, 96.9, 148.6, 161.9, 182.1, 187.5, 167.0, 115.6, 66.3, 37.6, 29.0};
    const double dhi[12] = {20.0, 27.9, 46.8, 59.3, 74.5, 78.4, 79.0, 66.8, 51.1, 36.1, 21.7, 17.5};
    for (int m = 0; m < 12; m++) { vienna.ghi[m] = ghi[m]; vienna.dhi[m] = dhi[m]; }

    const solar_maps clear = solar_from_horizons(grid, horizons, samples, surface_orientation{});
    const solar_maps real = solar_from_horizons(grid, horizons, samples, surface_orientation{}, vienna);
    // The roof sees the whole sky: its unshaded total is the climate's, split the same way.
    CHECK(real.unshaded.at(20, 20) == doctest::Approx(1281).epsilon(0.002));
    CHECK(real.diffuse.at(20, 20) == doctest::Approx(579).epsilon(0.002));
    CHECK(clear.unshaded.at(20, 20) > 1.3 * real.unshaded.at(20, 20));  // The clear sky's excess
    // Shade costs more of the clear sky's light (mostly beam) than of a cloudy year's.
    CHECK(real.access.at(20, 14) > clear.access.at(20, 14));

    // Only yearly totals: the year matches, and seasons follow the clear sky.
    const solar_maps yearly = solar_from_horizons(grid, horizons, samples, surface_orientation{},
                                                  sky_climate::yearly(1281, 579, "test"));
    CHECK(yearly.unshaded.at(20, 20) == doctest::Approx(1281).epsilon(0.002));
    CHECK(yearly.diffuse.at(20, 20) == doctest::Approx(579).epsilon(0.002));

    // A tilted panel also sees the ground: (1 - cos tilt) / 2 of its view, lit by the year's
    // level-ground light, reflected at the albedo. None of that reaches a level roof.
    surface_orientation panel;
    panel.panels = true;
    panel.tilt = 35;
    surface_orientation dark = panel;
    dark.albedo = 0;
    const double with = solar_from_horizons(grid, horizons, samples, panel, vienna).unshaded.at(20, 20);
    const double without = solar_from_horizons(grid, horizons, samples, dark, vienna).unshaded.at(20, 20);
    CHECK(with - without == doctest::Approx(0.2 * 1281 * (1 - std::cos(degrees_to_radians(35))) / 2).epsilon(0.01));
}

TEST_CASE("overlay sampling keeps a roof's values off the street and the street's off the roof") {
    block_scene scene;  // A 30 m block in a 200 m square
    analysis_grid grid(*scene.world, 0.2, 0.2, 40, 40);  // 5 m cells
    // A map that is 100 on the building and 0 on the ground.
    scalar_map map(40, 40);
    for (int y = 0; y < 40; y++)
        for (int x = 0; x < 40; x++)
            map.at(x, y) = grid.object(x, y) >= 0 ? 100 : 0;
    CHECK(grid.object(20, 20) == 0);
    CHECK(grid.object(0, 0) == -1);

    // Just inside the roof's east edge (x = +14.9 m), between a roof cell and a street cell.
    const double u_roof = (0.0149 + 0.1) / 0.2, v = 0.5 + 0.0025 / 0.2;
    CHECK(map.sample(u_roof, v) < 100);                          // Plain blending: a fringe
    CHECK(grid.sample_on(map, u_roof, v, 0) == doctest::Approx(100));  // On the roof: roof only
    CHECK(grid.sample_on(map, u_roof, v, -1) == doctest::Approx(0));   // On the street: street only

    // Away from any edge it is exactly the plain lookup.
    CHECK(grid.sample_on(map, 0.1, 0.13, -1) == map.sample(0.1, 0.13));
    // An object nowhere near: no data.
    CHECK(std::isnan(grid.sample_on(map, 0.05, 0.05, 0)));
}
