#include "doctest.h"

#include "rtheader.h"
#include "geometry/polygon.h"

#include <cmath>


namespace {

// Every triangle counter-clockwise, and their areas add up to the polygon's.
void check_triangulation(const polygon_triangles& t, double expected_area, size_t expected_count) {
    CHECK(t.triangles.size() == expected_count);
    for (const auto& tri : t.triangles)
        CHECK(orient2(t.points[tri[0]], t.points[tri[1]], t.points[tri[2]]) > 0);
    CHECK(triangles_area(t) == doctest::Approx(expected_area));
}

}  // namespace

TEST_CASE("clean_ring drops the closing repeat, duplicates and collinear corners") {
    const polygon_ring osm_square = {{0,0}, {1,0}, {1,0}, {2,0}, {2,2}, {0,2}, {0,0}};
    const polygon_ring ring = clean_ring(osm_square);
    REQUIRE(ring.size() == 4);  // (1,0) is a duplicate and also collinear
    CHECK(ring_area(ring) == doctest::Approx(4));

    CHECK(clean_ring({{0,0}, {1,1}, {2,2}}).empty());  // Degenerate: a line
}

TEST_CASE("convex and concave polygons triangulate to their area, either winding") {
    const polygon_ring square = {{0,0}, {3,0}, {3,3}, {0,3}};
    check_triangulation(triangulate_polygon(square), 9, 2);

    polygon_ring clockwise(square.rbegin(), square.rend());
    check_triangulation(triangulate_polygon(clockwise), 9, 2);

    // An L-shaped building: 6 corners, 4 triangles, one reflex corner.
    const polygon_ring ell = {{0,0}, {4,0}, {4,1}, {1,1}, {1,3}, {0,3}};
    check_triangulation(triangulate_polygon(ell), 4 + 2, 4);

    // A comb with deep notches: many reflex corners.
    const polygon_ring comb = {{0,0}, {5,0}, {5,3}, {4,3}, {4,1}, {3,1}, {3,3}, {2,3}, {2,1},
                               {1,1}, {1,3}, {0,3}};
    check_triangulation(triangulate_polygon(comb), 5*1 + 3*2*1, comb.size() - 2);
}

TEST_CASE("holes are bridged in and left empty") {
    const polygon_ring outer = {{0,0}, {10,0}, {10,10}, {0,10}};
    const polygon_ring courtyard = {{3,3}, {7,3}, {7,7}, {3,7}};
    // A bridge adds two corners, so n outer + h hole corners give n + h + 2*holes - 2 triangles.
    check_triangulation(triangulate_polygon(outer, {courtyard}), 100 - 16, 4 + 4 + 2 - 2);

    // Two courtyards, given in either winding.
    const polygon_ring left = {{1,1}, {1,4}, {4,4}, {4,1}};
    const polygon_ring right = {{6,6}, {9,6}, {9,9}, {6,9}};
    check_triangulation(triangulate_polygon(outer, {left, right}), 100 - 9 - 9, 4 + 8 + 4 - 2);
}

TEST_CASE("a triangle's centroid lies inside the polygon, not in a hole") {
    const polygon_ring outer = {{0,0}, {10,0}, {10,10}, {0,10}};
    const polygon_ring courtyard = {{3,3}, {7,3}, {7,7}, {3,7}};
    const polygon_triangles t = triangulate_polygon(outer, {courtyard});
    for (const auto& tri : t.triangles) {
        const double cx = (t.points[tri[0]].x + t.points[tri[1]].x + t.points[tri[2]].x) / 3;
        const double cy = (t.points[tri[0]].y + t.points[tri[1]].y + t.points[tri[2]].y) / 3;
        CHECK_FALSE((cx > 3 && cx < 7 && cy > 3 && cy < 7));
    }
}

TEST_CASE("broken input still terminates") {
    // A bow tie crosses itself; there is no right answer, only no hang and no crash.
    const polygon_ring bowtie = {{0,0}, {2,2}, {2,0}, {0,2}};
    const polygon_triangles t = triangulate_polygon(bowtie);
    CHECK(t.triangles.size() <= 2);
}


// --- Buildings -------------------------------------------------------------------------------

#include "city/buildings.h"
#include "geometry/bvh.h"

namespace {

// A flat square of terrain 200 m across at height 0, one world unit per kilometre.
struct flat_site {
    geo_region region{47.37, 8.54, 200};
    heightfield field{21, 21, 0.2, 0.2};
};

// A footprint `w` by `d` metres centred `east`/`north` metres from the region's centre.
building_footprint box_footprint(const geo_region& region, double east, double north,
                                 double w, double d, double height) {
    building_footprint fp;
    const double corners[4][2] = {{-w/2, -d/2}, {w/2, -d/2}, {w/2, d/2}, {-w/2, d/2}};
    for (const auto& c : corners) {
        geo_point g;
        region.offset(east + c[0], north + c[1], g.lat, g.lon);
        fp.outer.push_back(g);
    }
    fp.outer.push_back(fp.outer.front());  // OSM closes its rings
    fp.height_m = height;
    fp.height_from = height_source::tagged;
    return fp;
}

}  // namespace

TEST_CASE("geo_region local undoes offset") {
    const geo_region region{47.37, 8.54, 500};
    double lat, lon, east, north;
    region.offset(123.4, -56.7, lat, lon);
    region.local(lat, lon, east, north);
    CHECK(east == doctest::Approx(123.4).epsilon(1e-9));
    CHECK(north == doctest::Approx(-56.7).epsilon(1e-9));
}

TEST_CASE("a box footprint becomes a closed block with outward walls") {
    flat_site site;
    auto wall = make_shared<lambertian>(color(0.5, 0.5, 0.5));
    auto roof = make_shared<building_material>(color(0.4, 0.4, 0.4));
    const city_buildings city = extrude_buildings(
        {box_footprint(site.region, 10, 20, 20, 10, 30)}, site.region, site.field, 0.001, wall, roof);

    REQUIRE(city.buildings.size() == 1);
    CHECK(city.skipped == 0);
    CHECK(city.triangles.objects.size() == 2 + 4*2);  // Roof + four walls
    const building_info& b = city.buildings[0];
    CHECK(b.footprint_m2 == doctest::Approx(200).epsilon(1e-4));
    CHECK(b.roof_y == doctest::Approx(0.030));
    CHECK(b.centre.x() == doctest::Approx(0.010).epsilon(1e-4));
    CHECK(b.centre.z() == doctest::Approx(-0.020).epsilon(1e-4));  // North is -z

    // Straight down onto the roof: the roof is hit facing up, tagged with the building.
    hit_record rec;
    REQUIRE(city.triangles.hit(ray(point3(0.010, 1, -0.020), vec3(0,-1,0)), interval(0, infinity), rec));
    CHECK(rec.p.y() == doctest::Approx(0.030));
    CHECK(rec.front_face);
    CHECK(rec.object_id == 0);
    CHECK(rec.mat == roof.get());
    CHECK(rec.u == doctest::Approx(0.010 / 0.2 + 0.5).epsilon(1e-6));
    CHECK(rec.v == doctest::Approx(-0.020 / 0.2 + 0.5).epsilon(1e-6));

    // From each side at mid-height, a wall facing the ray (front face), never a back face.
    const vec3 dirs[4] = {vec3(1,0,0), vec3(-1,0,0), vec3(0,0,1), vec3(0,0,-1)};
    for (const vec3& d : dirs) {
        const point3 from = point3(0.010, 0.015, -0.020) - 0.08 * d;
        REQUIRE(city.triangles.hit(ray(from, d), interval(0, infinity), rec));
        CHECK(rec.front_face);
        CHECK(rec.mat == wall.get());
    }
}

TEST_CASE("buildings stand on sloping ground; edge ones are cut off, outside ones dropped") {
    flat_site site;
    for (int j = 0; j < site.field.rows(); j++)
        for (int i = 0; i < site.field.cols(); i++)
            site.field.at(i, j) = 0.001 * i;  // Rising 1 m per 10 m cell eastward

    auto mat = make_shared<lambertian>(color(0.5, 0.5, 0.5));
    const city_buildings city = extrude_buildings(
        {box_footprint(site.region, 0, 0, 20, 20, 10),
         box_footprint(site.region, 95, 0, 20, 20, 10),    // Pokes 5 m past the east edge
         box_footprint(site.region, 130, 0, 20, 20, 10)},  // Wholly outside
        site.region, site.field, 0.001, mat, mat);

    REQUIRE(city.buildings.size() == 2);
    CHECK(city.skipped == 0);
    CHECK(city.outside == 1);
    CHECK(city.clipped == 1);
    // Seated on the lowest corner (west side, x = -10 m, ground at 9 m), roof 10 m above it.
    CHECK_FALSE(city.buildings[0].clipped);
    CHECK(city.buildings[0].ground_y == doctest::Approx(0.009));
    CHECK(city.buildings[0].roof_y == doctest::Approx(0.019));
    // The edge one keeps the 15 m inside the square: 15 x 20 m.
    CHECK(city.buildings[1].clipped);
    CHECK(city.buildings[1].footprint_m2 == doctest::Approx(300).epsilon(1e-3));
}

TEST_CASE("clipping a ring to a box") {
    const polygon_ring square = {{-1,-1}, {3,-1}, {3,3}, {-1,3}};
    CHECK(ring_area(clip_ring_to_box(square, 0, 0, 2, 2)) == doctest::Approx(4));  // Box inside
    CHECK(ring_area(clip_ring_to_box(square, 2, 2, 5, 5)) == doctest::Approx(1));  // Corner overlap
    CHECK(clip_ring_to_box(square, 4, 4, 5, 5).empty());                           // No overlap
    // A U shape whose two arms both cross the box's top edge.
    const polygon_ring u = {{0,0}, {3,0}, {3,4}, {2,4}, {2,1}, {1,1}, {1,4}, {0,4}};
    const polygon_ring cut = clip_ring_to_box(u, -1, -1, 5, 2);
    CHECK(ring_area(cut) == doctest::Approx(3 * 1 + 2 * 1));  // Base plus the arms up to y = 2
    CHECK(triangles_area(triangulate_polygon(cut)) == doctest::Approx(5));
}

TEST_CASE("a building's shadow reaches as far as trigonometry says") {
    flat_site site;
    auto mat = make_shared<lambertian>(color(0.5, 0.5, 0.5));
    // A 20 m tall, 40 m wide slab centred on the origin, 4 m deep north to south.
    city_buildings city = extrude_buildings({box_footprint(site.region, 0, 0, 40, 4, 20)},
                                            site.region, site.field, 0.001, mat, mat);
    bvh_node world(city.triangles);

    // Sun due south at 45 degrees: the shadow falls north, 20 m beyond the north wall (at 2 m).
    const vec3 to_sun = unit_vector(vec3(0, 1, 1));  // South is +z
    auto shaded = [&](double north_m) {
        return world.occluded(ray(point3(0, 0.0001, -north_m * 0.001), to_sun), interval(0, infinity));
    };
    CHECK(shaded(5));
    CHECK(shaded(21));
    CHECK_FALSE(shaded(23));
    CHECK_FALSE(shaded(-5));  // South of the slab: in the sun
}


// --- JSON and Overpass -----------------------------------------------------------------------

#include "city/json.h"
#include "city/osm.h"

TEST_CASE("json reader: values, nesting, escapes and errors") {
    json_value v;
    REQUIRE(json_value::parse(R"( {"a": [1, -2.5e2, true, false, null], "s": "x\"\\\/\né😀", "o": {}} )", v));
    REQUIRE(v.is_object());
    const json_value* a = v.find("a");
    REQUIRE(a);
    REQUIRE(a->items().size() == 5);
    CHECK(a->items()[0].as_number() == 1);
    CHECK(a->items()[1].as_number() == -250);
    CHECK(a->items()[2].as_bool());
    CHECK(a->items()[4].is_null());
    CHECK(v.string_or("s") == "x\"\\/\n\xC3\xA9\xF0\x9F\x98\x80");  // é and an emoji in UTF-8
    CHECK(v.find("o")->is_object());
    CHECK(v.number_or("missing", 7) == 7);

    size_t at = 0;
    CHECK_FALSE(json_value::parse("{\"a\": [1, 2}", v, &at));
    CHECK(at == 11);
    CHECK_FALSE(json_value::parse("\"unterminated", v));
    CHECK_FALSE(json_value::parse("[1] trailing", v));
    CHECK_FALSE(json_value::parse("\"bad \\q escape\"", v));
    CHECK_FALSE(json_value::parse(std::string(10000, '['), v));  // Too deep: refused, no crash
}

TEST_CASE("osm height tags: metres, feet, levels and defaults") {
    double m;
    CHECK(osm_detail::parse_length("12", m));      CHECK(m == 12);
    CHECK(osm_detail::parse_length("12.5 m", m));  CHECK(m == 12.5);
    CHECK(osm_detail::parse_length("12,5", m));    CHECK(m == 12.5);
    CHECK(osm_detail::parse_length("100'", m));    CHECK(m == doctest::Approx(30.48));
    CHECK(osm_detail::parse_length("40 ft", m));   CHECK(m == doctest::Approx(12.192));
    CHECK_FALSE(osm_detail::parse_length("tall", m));
    CHECK(osm_detail::default_height("house") == 6);
    CHECK(osm_detail::default_height("yes") == 9);
}

namespace {

// A square way of `d` degrees at (lat, lon), closed, in Overpass `out geom` form.
std::string square_geometry(double lat, double lon, double d) {
    char buf[400];
    std::snprintf(buf, sizeof buf,
        "[{\"lat\":%.7f,\"lon\":%.7f},{\"lat\":%.7f,\"lon\":%.7f},{\"lat\":%.7f,\"lon\":%.7f},"
        "{\"lat\":%.7f,\"lon\":%.7f},{\"lat\":%.7f,\"lon\":%.7f}]",
        lat, lon, lat, lon + d, lat + d, lon + d, lat + d, lon, lat, lon);
    return buf;
}

}  // namespace

TEST_CASE("overpass response: ways, height sources, multipolygons and parts") {
    // 1: tagged height. 2: levels + roof levels. 3: house with nothing (guessed).
    // 4: a courtyard multipolygon whose outer ring comes in two pieces.
    // 5: an outline with a part (6) inside it, so 5 is replaced by 6.
    const std::string json = std::string("{\"version\":0.6,\"elements\":[") +
        "{\"type\":\"way\",\"id\":1,\"tags\":{\"building\":\"yes\",\"height\":\"20\"},\"geometry\":" +
            square_geometry(47.0, 8.0, 0.0001) + "}," +
        "{\"type\":\"way\",\"id\":2,\"tags\":{\"building\":\"apartments\",\"building:levels\":\"4\","
            "\"roof:levels\":\"1\"},\"geometry\":" + square_geometry(47.001, 8.0, 0.0001) + "}," +
        "{\"type\":\"way\",\"id\":3,\"tags\":{\"building\":\"house\"},\"geometry\":" +
            square_geometry(47.002, 8.0, 0.0001) + "}," +
        "{\"type\":\"relation\",\"id\":4,\"tags\":{\"type\":\"multipolygon\",\"building\":\"yes\"},"
            "\"members\":["
            "{\"type\":\"way\",\"ref\":40,\"role\":\"outer\",\"geometry\":["
                "{\"lat\":47.003,\"lon\":8.0},{\"lat\":47.003,\"lon\":8.001},{\"lat\":47.004,\"lon\":8.001}]},"
            "{\"type\":\"way\",\"ref\":41,\"role\":\"outer\",\"geometry\":["
                "{\"lat\":47.003,\"lon\":8.0},{\"lat\":47.004,\"lon\":8.0},{\"lat\":47.004,\"lon\":8.001}]},"
            "{\"type\":\"way\",\"ref\":42,\"role\":\"inner\",\"geometry\":" +
                square_geometry(47.0034, 8.0004, 0.0002) + "}]}," +
        "{\"type\":\"way\",\"id\":5,\"tags\":{\"building\":\"yes\"},\"geometry\":" +
            square_geometry(47.005, 8.0, 0.001) + "}," +
        "{\"type\":\"way\",\"id\":6,\"tags\":{\"building:part\":\"yes\",\"height\":\"50\"},\"geometry\":" +
            square_geometry(47.0052, 8.0002, 0.0003) + "}," +
        "{\"type\":\"way\",\"id\":7,\"tags\":{\"highway\":\"residential\"},\"geometry\":" +
            square_geometry(47.0, 8.0, 0.001) + "}" +
        "]}";

    osm_buildings osm;
    REQUIRE(parse_overpass_buildings(json, osm));
    CHECK(osm.outlines_replaced_by_parts == 1);
    CHECK(osm.unusable == 0);
    REQUIRE(osm.footprints.size() == 5);  // 1, 2, 3, 4 and part 6; road 7 and outline 5 dropped

    auto by_id = [&](int64_t id) -> const building_footprint& {
        for (const auto& f : osm.footprints) if (f.osm_id == id) return f;
        FAIL("missing id " << id);
        return osm.footprints.front();
    };
    CHECK(by_id(1).height_m == 20);
    CHECK(by_id(1).height_from == height_source::tagged);
    CHECK(by_id(2).height_m == 15);
    CHECK(by_id(2).height_from == height_source::levels);
    CHECK(by_id(3).height_m == 6);
    CHECK(by_id(3).height_from == height_source::guessed);
    CHECK(by_id(4).outer.size() == 5);  // Two pieces joined into one closed square
    CHECK(by_id(4).holes.size() == 1);
    CHECK(by_id(6).parent_osm_id == 5);
    CHECK(by_id(6).height_m == 50);
}

TEST_CASE("overpass errors and the query") {
    osm_buildings osm;
    CHECK_FALSE(parse_overpass_buildings("<html>busy</html>", osm));
    CHECK_FALSE(osm.error.empty());
    CHECK_FALSE(parse_overpass_buildings("{\"remark\":\"runtime error: timeout\"}", osm));
    CHECK(osm.error == "runtime error: timeout");

    const std::string q = overpass_query(geo_region{47.37, 8.54, 400});
    CHECK(q.find("[out:json]") == 0);
    CHECK(q.find("out geom;") != std::string::npos);
    CHECK(q.find("(47.368") != std::string::npos);  // South edge, about 200 m below the centre
}

TEST_CASE("parsed footprints extrude end to end") {
    const geo_region region{47.0, 8.0, 200};
    double lat, lon;
    region.offset(-5, -5, lat, lon);
    const std::string json = "{\"elements\":[{\"type\":\"way\",\"id\":9,\"tags\":{\"building\":\"yes\","
        "\"height\":\"12\"},\"geometry\":" + square_geometry(lat, lon, 0.0001) + "}]}";
    osm_buildings osm;
    REQUIRE(parse_overpass_buildings(json, osm));
    heightfield flat(11, 11, 0.2, 0.2);
    auto mat = make_shared<lambertian>(color(0.5, 0.5, 0.5));
    const city_buildings city = extrude_buildings(osm.footprints, region, flat, 0.001, mat, mat);
    REQUIRE(city.buildings.size() == 1);
    CHECK(city.buildings[0].osm_id == 9);
    CHECK(city.buildings[0].roof_y == doctest::Approx(0.012));
    // 0.0001 degrees is about 11.1 m north-south and 7.6 m east-west at 47 degrees north.
    CHECK(city.buildings[0].footprint_m2 == doctest::Approx(11.12 * 7.58).epsilon(0.01));
}


// --- Sun through the day, and city ground ----------------------------------------------------

#include "lighting/solar.h"

TEST_CASE("sunrise and sunset") {
    double rise, set;
    // The equator at an equinox: twelve hours of day. Noon falls about 7.5 minutes late in
    // mean solar time, because the equation of time is about -7.5 minutes in late March.
    REQUIRE(sunrise_sunset(0, 80, rise, set));
    CHECK(set - rise == doctest::Approx(12).epsilon(0.01));
    CHECK(0.5 * (rise + set) == doctest::Approx(12 + 7.5 / 60).epsilon(0.002));

    // Vienna at midsummer: about 16 hours of day; at midwinter about 8.5.
    REQUIRE(sunrise_sunset(48.2, 172, rise, set));
    CHECK(set - rise == doctest::Approx(16.0).epsilon(0.02));
    REQUIRE(sunrise_sunset(48.2, 355, rise, set));
    CHECK(set - rise == doctest::Approx(8.4).epsilon(0.03));

    // Polar night and polar day.
    CHECK_FALSE(sunrise_sunset(80, 355, rise, set));
    REQUIRE(sunrise_sunset(80, 172, rise, set));
    CHECK(rise == 0);
    CHECK(set == 24);
}

TEST_CASE("smoothing a heightfield flattens steps and keeps flat ground flat") {
    heightfield field(32, 32, 1, 1);
    for (int j = 0; j < 32; j++)
        for (int i = 0; i < 32; i++)
            field.at(i, j) = i < 16 ? 0.0 : 1.0;  // A one-unit step
    field.smooth(2);
    CHECK(field.at(0, 5) == doctest::Approx(0));
    CHECK(field.at(31, 5) == doctest::Approx(1));
    CHECK(field.at(15, 5) > 0.1);   // The step is now a ramp
    CHECK(field.at(16, 5) < 0.9);
    CHECK(field.at(15, 5) + field.at(16, 5) == doctest::Approx(1));  // Symmetric about the step
    for (int i = 1; i < 32; i++)
        CHECK(field.at(i, 5) >= field.at(i - 1, 5));  // Still monotone: no ringing
}

TEST_CASE("overpass: roof shape and heritage flags, inherited by building parts") {
    const std::string json = std::string("{\"elements\":[") +
        "{\"type\":\"way\",\"id\":1,\"tags\":{\"building\":\"yes\",\"roof:shape\":\"flat\"},\"geometry\":" +
            square_geometry(47.0, 8.0, 0.0001) + "}," +
        "{\"type\":\"way\",\"id\":2,\"tags\":{\"building\":\"house\",\"roof:shape\":\"gabled\"},\"geometry\":" +
            square_geometry(47.001, 8.0, 0.0001) + "}," +
        "{\"type\":\"way\",\"id\":3,\"tags\":{\"building\":\"church\",\"heritage\":\"2\"},\"geometry\":" +
            square_geometry(47.002, 8.0, 0.001) + "}," +
        "{\"type\":\"way\",\"id\":4,\"tags\":{\"building:part\":\"yes\",\"height\":\"30\"},\"geometry\":" +
            square_geometry(47.0022, 8.0002, 0.0003) + "}," +
        "{\"type\":\"way\",\"id\":5,\"tags\":{\"building\":\"yes\",\"heritage\":\"no\"},\"geometry\":" +
            square_geometry(47.004, 8.0, 0.0001) + "}" +
        "]}";
    osm_buildings osm;
    REQUIRE(parse_overpass_buildings(json, osm));
    auto by_id = [&](int64_t id) -> const building_footprint& {
        for (const auto& f : osm.footprints) if (f.osm_id == id) return f;
        FAIL("missing id " << id);
        return osm.footprints.front();
    };
    CHECK(by_id(1).roof == roof_kind::flat);
    CHECK(by_id(2).roof == roof_kind::pitched);
    CHECK(by_id(5).roof == roof_kind::unknown);
    CHECK_FALSE(by_id(1).heritage);
    CHECK_FALSE(by_id(5).heritage);  // heritage=no
    CHECK(by_id(4).heritage);        // A part of the listed church (its outline, 3, is replaced)
    CHECK(by_id(4).parent_osm_id == 3);
}
