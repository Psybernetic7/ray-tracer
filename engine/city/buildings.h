#ifndef BUILDINGS_H
#define BUILDINGS_H

#include "rtheader.h"
#include "geometry/heightfield.h"
#include "geometry/hittable_list.h"
#include "geometry/polygon.h"
#include "geometry/triangle.h"
#include "render/material.h"
#include "terrain/dem.h"

#include <cstdint>
#include <functional>
#include <vector>


// Buildings as solid blocks standing on the terrain: each footprint (a ring of latitude/longitude
// corners, maybe with courtyards) is pushed straight up to its height, with walls round every
// edge and a flat roof on top.
//
// Every block runs all the way down into the ground, even where OSM says a part starts higher
// up (a walkway, an overhanging upper floor). That keeps the city a 2.5D surface, one height per
// point on the ground with nothing hanging over, and the horizon-map optimisation depends on
// exactly that: along any compass direction, a blocked ray means every lower ray is blocked
// too. Filling in the space under an overhang costs a little shade accuracy right below it.

struct geo_point {
    double lat = 0, lon = 0;
};

// Where a building's height came from: OSM coverage is uneven, and a report on a roof's shade
// has to say how much of it rests on a guess.
enum class height_source {
    tagged,   // A height tag: measured or surveyed
    levels,   // Storeys counted by a mapper, times a typical storey height
    guessed,  // Nothing in the data; a default for the building type
};

// What OSM says about the roof's shape. Every roof is modelled flat; this only flags the ones
// known not to be, whose real yield depends on which way their slopes face.
enum class roof_kind { unknown, flat, pitched };

inline const char* roof_kind_name(roof_kind r) {
    switch (r) {
        case roof_kind::flat:    return "flat";
        case roof_kind::pitched: return "pitched";
        default:                 return "unknown";
    }
}

inline const char* height_source_name(height_source s) {
    switch (s) {
        case height_source::tagged: return "tagged";
        case height_source::levels: return "levels";
        default:                    return "guessed";
    }
}

struct building_footprint {
    std::vector<geo_point> outer;
    std::vector<std::vector<geo_point>> holes;  // Courtyards
    double        height_m = 9;      // From the ground to the roof
    height_source height_from = height_source::guessed;
    int64_t       osm_id = 0;        // Way or relation id, for reports and links back to OSM
    bool          osm_relation = false;     // The id is a relation's (OSM numbers each kind apart)
    int64_t       parent_osm_id = 0; // For a building:part, the outline it belongs to (0: none)
    bool          parent_relation = false;
    roof_kind     roof = roof_kind::unknown;
    bool          heritage = false;  // Listed or protected: panels usually need permission
};

// What is known about each building once it stands in the scene. Its index in
// city_buildings::buildings is the object id its triangles report on a hit.
struct building_info {
    int64_t osm_id = 0;
    bool    osm_relation = false;
    int64_t parent_osm_id = 0;
    bool    parent_relation = false;
    double  height_m = 0;
    height_source height_from = height_source::guessed;
    roof_kind roof = roof_kind::unknown;
    bool    heritage = false;
    double  footprint_m2 = 0;    // Roof area, courtyards excluded (inside the terrain only)
    bool    clipped = false;     // Cut off at the edge of the terrain
    double  ground_y = 0;        // World height of the lowest ground under the footprint
    double  roof_y = 0;          // World height of the roof
    point3  centre;              // Centroid of the footprint's corners, at roof height
};

// A diffuse surface with a plain colour that an analysis overlay can repaint, the way it
// repaints the terrain. Roofs take overlays (that is where the panels go); walls don't.
class building_material : public material {
  public:
    color albedo;
    overlay_function overlay;

    explicit building_material(const color& albedo) : albedo(albedo) {}

    bool scatter(const ray& r_in, const hit_record& rec, color& attenuation, ray& scattered)
    const override {
        auto scatter_direction = rec.normal + random_unit_vector();
        if (scatter_direction.near_zero())
            scatter_direction = rec.normal;
        scattered = ray(rec.p, scatter_direction);
        attenuation = albedo_at(rec);
        return true;
    }

    bool diffuse_albedo(const hit_record& rec, color& out) const override {
        out = albedo_at(rec);
        return true;
    }

  private:
    color albedo_at(const hit_record& rec) const {
        return overlay ? overlay(rec.u, rec.v, rec.object_id, albedo) : albedo;
    }
};

struct city_buildings {
    hittable_list triangles;
    std::vector<building_info> buildings;
    int skipped = 0;  // Footprints dropped for broken geometry
    int outside = 0;  // Footprints wholly outside the terrain (Overpass returns whatever
                      // touches its box, which is a little wider than the square)
    int clipped = 0;  // Buildings cut off at the terrain's edge
};

// Puts the footprints on the terrain. `region` is the square the terrain was cut from and
// `terrain` its heightfield, `units_per_metre` the world scale (0.001: kilometres). A building
// that crosses the edge of the square is cut off along it, so it stands inside the block like
// everything else, still casting its shadow on its neighbours; its footprint_m2 is the part
// inside, and `clipped` says so.
//
// Roof corners carry the terrain's u,v (0..1 across the field), so an analysis map indexed
// like the terrain's colours the roofs with no extra bookkeeping.
inline city_buildings extrude_buildings(const std::vector<building_footprint>& footprints,
                                        const geo_region& region, const heightfield& terrain,
                                        double units_per_metre,
                                        shared_ptr<material> wall_material,
                                        shared_ptr<material> roof_material) {
    city_buildings city;
    const double k = units_per_metre;
    const double half = 0.5 * region.extent_m;
    const double size_x = terrain.size_x(), size_z = terrain.size_z();

    // Corners closer than a centimetre are one corner.
    constexpr double tolerance_m = 0.01;
    // How far walls reach below the lowest ground, so no gap shows on a slope.
    constexpr double footing_m = 1.0;

    auto to_local = [&](const std::vector<geo_point>& ring) {
        polygon_ring out;
        out.reserve(ring.size());
        for (const geo_point& g : ring) {
            point2 p;
            region.local(g.lat, g.lon, p.x, p.y);  // x east, y north, metres
            out.push_back(p);
        }
        return out;
    };
    // Metres east/north to world x,z (north is -z).
    auto world_x = [&](const point2& p) { return p.x * k; };
    auto world_z = [&](const point2& p) { return -p.y * k; };

    for (const building_footprint& fp : footprints) {
        polygon_ring outer = clean_ring(to_local(fp.outer), tolerance_m);
        if (outer.size() < 3 || fp.height_m <= 0) { city.skipped++; continue; }

        // A building across the edge is cut off there, like everything else in the block.
        bool inside = true;
        for (const point2& p : outer)
            if (std::fabs(p.x) > half || std::fabs(p.y) > half) { inside = false; break; }
        if (!inside) {
            outer = clean_ring(clip_ring_to_box(outer, -half, -half, half, half), tolerance_m);
            if (outer.size() < 3) { city.outside++; continue; }
        }

        std::vector<polygon_ring> holes;
        for (const auto& h : fp.holes) {
            polygon_ring hole = clean_ring(to_local(h), tolerance_m);
            if (!inside) hole = clean_ring(clip_ring_to_box(hole, -half, -half, half, half), tolerance_m);
            if (hole.size() >= 3) holes.push_back(std::move(hole));
        }

        const polygon_triangles roof = triangulate_polygon(outer, holes, tolerance_m);
        if (roof.triangles.empty()) { city.skipped++; continue; }

        // Seat the building on the lowest ground under its corners and centre.
        double cx = 0, cy = 0;
        for (const point2& p : outer) { cx += p.x; cy += p.y; }
        cx /= double(outer.size());
        cy /= double(outer.size());
        double ground = terrain.height_at(cx * k, -cy * k);
        double highest = ground;
        for (const point2& p : outer) {
            const double g = terrain.height_at(world_x(p), world_z(p));
            ground = std::fmin(ground, g);
            highest = std::fmax(highest, g);
        }
        const double base_y = ground - footing_m * k;
        // A short building on a steep slope would otherwise sink below the uphill ground.
        const double roof_y = std::fmax(ground + fp.height_m * k, highest + 0.5 * k);

        const int id = int(city.buildings.size());
        building_info info;
        info.osm_id = fp.osm_id;
        info.osm_relation = fp.osm_relation;
        info.parent_relation = fp.parent_relation;
        info.parent_osm_id = fp.parent_osm_id;
        info.height_m = fp.height_m;
        info.height_from = fp.height_from;
        info.roof = fp.roof;
        info.heritage = fp.heritage;
        info.footprint_m2 = triangles_area(roof);
        info.clipped = !inside;
        if (!inside) city.clipped++;
        info.ground_y = ground;
        info.roof_y = roof_y;
        info.centre = point3(cx * k, roof_y, -cy * k);
        city.buildings.push_back(info);

        auto add = [&](shared_ptr<triangle> t) {
            t->set_object_id(id);
            city.triangles.add(t);
        };

        // Roof: flat, normal straight up, u,v from the world position like the terrain's.
        auto roof_vertex = [&](const point2& p) {
            const double x = world_x(p), z = world_z(p);
            return vertex{point3(x, roof_y, z), vec3(0,1,0), x / size_x + 0.5, z / size_z + 0.5};
        };
        for (const auto& tri : roof.triangles) {
            const vertex a = roof_vertex(roof.points[tri[0]]);
            vertex b = roof_vertex(roof.points[tri[1]]);
            vertex c = roof_vertex(roof.points[tri[2]]);
            // Counter-clockwise from above in east/north is clockwise in x/z (z points south),
            // so check the geometric normal rather than trust either convention.
            if (cross(b.p - a.p, c.p - a.p).y() < 0) std::swap(b, c);
            add(make_shared<triangle>(a, b, c, roof_material));
        }

        // Walls: one quad per edge, wound so the geometric normal faces out of the building.
        // The outer ring runs counter-clockwise and holes clockwise (in east/north), which puts
        // the building on the left of every edge and the outside on its right.
        auto walls = [&](polygon_ring ring, bool counter_clockwise) {
            if ((ring_area2(ring) > 0) != counter_clockwise)
                std::reverse(ring.begin(), ring.end());
            for (size_t i = 0, n = ring.size(); i < n; i++) {
                const point2& pa = ring[i];
                const point2& pb = ring[(i + 1) % n];
                const point3 a(world_x(pa), roof_y, world_z(pa)), b(world_x(pb), roof_y, world_z(pb));
                const point3 a0(a.x(), base_y, a.z()), b0(b.x(), base_y, b.z());
                // Right of the edge in east/north, as a world vector.
                const vec3 outward((pb.y - pa.y), 0, (pb.x - pa.x));
                if (dot(cross(b - a, a0 - a), outward) > 0) {
                    add(make_shared<triangle>(a, b, a0, wall_material));
                    add(make_shared<triangle>(b, b0, a0, wall_material));
                } else {
                    add(make_shared<triangle>(a, a0, b, wall_material));
                    add(make_shared<triangle>(b, a0, b0, wall_material));
                }
            }
        };
        walls(outer, true);
        for (const polygon_ring& hole : holes)
            walls(hole, false);
    }

    return city;
}

#endif
