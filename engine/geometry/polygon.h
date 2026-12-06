#ifndef POLYGON_H
#define POLYGON_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>


// Flat polygons in the plane, and cutting them into triangles. Building footprints arrive as
// rings of corners (sometimes with courtyards cut out of them), and a flat roof is that ring
// filled in, so the roof needs triangles before the BVH can hold it.

struct point2 {
    double x = 0, y = 0;
};

using polygon_ring = std::vector<point2>;

// Twice the signed area: positive when the ring runs counter-clockwise (x right, y up).
inline double ring_area2(const polygon_ring& ring) {
    double sum = 0;
    for (size_t i = 0, n = ring.size(); i < n; i++) {
        const point2& a = ring[i];
        const point2& b = ring[(i + 1) % n];
        sum += a.x * b.y - b.x * a.y;
    }
    return sum;
}

inline double ring_area(const polygon_ring& ring) { return 0.5 * std::fabs(ring_area2(ring)); }

// Twice the signed area of triangle abc: positive when a, b, c turn counter-clockwise.
inline double orient2(const point2& a, const point2& b, const point2& c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

// Tidies a ring the way real data needs: OSM closes every ring by repeating its first corner,
// mappers leave duplicate nodes, and straight walls are often split by extra nodes. Collinear
// corners are dropped because a zero-area "ear" there would stall the clipper. `tolerance` is a
// length: corners closer than it count as the same corner.
inline polygon_ring clean_ring(const polygon_ring& input, double tolerance = 1e-9) {
    polygon_ring ring;
    ring.reserve(input.size());
    for (const point2& p : input) {
        if (!ring.empty() && std::fabs(p.x - ring.back().x) <= tolerance
                          && std::fabs(p.y - ring.back().y) <= tolerance)
            continue;
        ring.push_back(p);
    }
    while (ring.size() > 1 && std::fabs(ring.front().x - ring.back().x) <= tolerance
                           && std::fabs(ring.front().y - ring.back().y) <= tolerance)
        ring.pop_back();

    // Remove collinear corners until none are left (removing one can make its neighbour one).
    bool changed = true;
    while (changed && ring.size() >= 3) {
        changed = false;
        for (size_t i = 0; i < ring.size() && ring.size() >= 3; i++) {
            const size_t n = ring.size();
            const point2& a = ring[(i + n - 1) % n];
            const point2& b = ring[i];
            const point2& c = ring[(i + 1) % n];
            const double scale = std::fmax(std::hypot(c.x - a.x, c.y - a.y), tolerance);
            if (std::fabs(orient2(a, b, c)) <= tolerance * scale) {
                ring.erase(ring.begin() + std::ptrdiff_t(i));
                changed = true;
                i--;  // Look at the corner that moved into this slot
            }
        }
    }
    if (ring.size() < 3)
        ring.clear();
    return ring;
}

// The part of a ring inside an axis-aligned box (Sutherland-Hodgman: clip against each side in
// turn). Exact for any simple ring, convex or not, because the box is convex. A concave ring
// whose inside leaves the box and comes back can end up with two pieces joined by edges that
// run along the box's side; the triangulator copes with those. Empty if nothing is inside.
inline polygon_ring clip_ring_to_box(const polygon_ring& ring, double min_x, double min_y,
                                     double max_x, double max_y) {
    polygon_ring current = ring, next;
    // Each side as: which coordinate, the limit, and whether inside means >= (true) or <=.
    const struct { bool use_x; double limit; bool keep_above; } sides[4] = {
        {true, min_x, true}, {true, max_x, false}, {false, min_y, true}, {false, max_y, false}};
    for (const auto& side : sides) {
        if (current.empty()) break;
        next.clear();
        auto value  = [&](const point2& p) { return side.use_x ? p.x : p.y; };
        auto inside = [&](const point2& p) {
            return side.keep_above ? value(p) >= side.limit : value(p) <= side.limit;
        };
        for (size_t i = 0, n = current.size(); i < n; i++) {
            const point2& a = current[i];
            const point2& b = current[(i + 1) % n];
            const bool a_in = inside(a), b_in = inside(b);
            if (a_in) next.push_back(a);
            if (a_in != b_in) {
                const double t = (side.limit - value(a)) / (value(b) - value(a));
                next.push_back({a.x + t * (b.x - a.x), a.y + t * (b.y - a.y)});
            }
        }
        current.swap(next);
    }
    return current.size() >= 3 ? current : polygon_ring{};
}

// A filled polygon cut into triangles. `points` holds every corner of the outer ring and its
// holes, and each triangle indexes into it, counter-clockwise.
struct polygon_triangles {
    std::vector<point2> points;
    std::vector<std::array<int, 3>> triangles;
};

namespace polygon_detail {

inline bool point_in_triangle(const point2& p, const point2& a, const point2& b, const point2& c) {
    // Inclusive of the boundary, so a corner sitting exactly on a candidate ear blocks it.
    return orient2(a, b, p) >= 0 && orient2(b, c, p) >= 0 && orient2(c, a, p) >= 0;
}

// Splices one hole into the outer ring with a pair of coincident "bridge" edges, so the result
// is a single ring the ear clipper can handle (David Eberly, "Triangulation by Ear Clipping").
// The hole's rightmost corner M looks right along +x; the first outer edge it sees has an end P
// that M can reach, unless another reflex corner sits inside triangle M-I-P, in which case the
// one at the smallest angle from the ray is used instead. The outer ring runs counter-clockwise
// and the hole clockwise, so walking out along the bridge, round the hole and back keeps the
// interior on the left all the way.
inline void bridge_hole(std::vector<int>& outer, const std::vector<int>& hole,
                        const std::vector<point2>& pts) {
    size_t m_at = 0;
    for (size_t i = 1; i < hole.size(); i++)
        if (pts[hole[i]].x > pts[hole[m_at]].x) m_at = i;
    const point2 m = pts[hole[m_at]];

    // Nearest crossing of the ray from M with an outer edge.
    double best_x = INFINITY;
    size_t edge = 0;
    point2 crossing;
    for (size_t i = 0, n = outer.size(); i < n; i++) {
        const point2& a = pts[outer[i]];
        const point2& b = pts[outer[(i + 1) % n]];
        if ((a.y > m.y) == (b.y > m.y) && a.y != m.y && b.y != m.y)
            continue;  // The edge lies wholly above or below the ray
        if (a.y == b.y) {
            if (a.y != m.y) continue;
            const double x = std::fmin(a.x, b.x);
            if (x >= m.x && x < best_x) { best_x = x; edge = i; crossing = {x, m.y}; }
            continue;
        }
        const double t = (m.y - a.y) / (b.y - a.y);
        if (t < 0 || t > 1) continue;
        const double x = a.x + t * (b.x - a.x);
        if (x >= m.x && x < best_x) { best_x = x; edge = i; crossing = {x, m.y}; }
    }

    size_t p_at;
    if (best_x == INFINITY) {
        // Degenerate data (the hole pokes outside the outer ring). Bridge to the nearest corner
        // so the roof still gets triangles, even if this one may overlap a little.
        p_at = 0;
        double best_d = INFINITY;
        for (size_t i = 0; i < outer.size(); i++) {
            const double d = std::hypot(pts[outer[i]].x - m.x, pts[outer[i]].y - m.y);
            if (d < best_d) { best_d = d; p_at = i; }
        }
    } else {
        const size_t n = outer.size();
        const size_t ia = edge, ib = (edge + 1) % n;
        // Of the edge's two ends, the one further along +x is visible unless something blocks it.
        p_at = pts[outer[ia]].x > pts[outer[ib]].x ? ia : ib;
        const point2 p = pts[outer[p_at]];

        // Reflex corners inside triangle M, I, P would block the bridge. Of those, pick the one
        // closest in angle to the ray (ties broken by distance).
        const point2 tri_b = p.y > m.y ? crossing : p;
        const point2 tri_c = p.y > m.y ? p : crossing;
        double best_angle = INFINITY, best_dist = INFINITY;
        for (size_t i = 0; i < n; i++) {
            if (i == p_at) continue;
            const point2& c = pts[outer[i]];
            const point2& prev = pts[outer[(i + n - 1) % n]];
            const point2& next = pts[outer[(i + 1) % n]];
            if (orient2(prev, c, next) > 0) continue;  // Convex corner: cannot block
            if (!point_in_triangle(c, m, tri_b, tri_c)) continue;
            const double angle = std::fabs(std::atan2(c.y - m.y, c.x - m.x));
            const double dist = std::hypot(c.x - m.x, c.y - m.y);
            if (angle < best_angle || (angle == best_angle && dist < best_dist)) {
                best_angle = angle;
                best_dist = dist;
                p_at = i;
            }
        }
    }

    // outer[0..p_at], M, the rest of the hole back round to M, then P again, then the rest.
    std::vector<int> merged;
    merged.reserve(outer.size() + hole.size() + 2);
    merged.insert(merged.end(), outer.begin(), outer.begin() + std::ptrdiff_t(p_at) + 1);
    for (size_t k = 0; k <= hole.size(); k++)
        merged.push_back(hole[(m_at + k) % hole.size()]);
    merged.push_back(outer[p_at]);
    merged.insert(merged.end(), outer.begin() + std::ptrdiff_t(p_at) + 1, outer.end());
    outer.swap(merged);
}

}  // namespace polygon_detail

// Ear clipping: repeatedly cut off a corner whose triangle is convex and holds no other corner.
// O(n^2), which is nothing for building footprints (tens of corners, rarely a few hundred).
// Rings may run either way round and may repeat their first corner; they are cleaned first.
inline polygon_triangles triangulate_polygon(const polygon_ring& outer_input,
                                             const std::vector<polygon_ring>& holes_input = {},
                                             double tolerance = 1e-9) {
    using namespace polygon_detail;
    polygon_triangles out;

    polygon_ring outer = clean_ring(outer_input, tolerance);
    if (outer.size() < 3)
        return out;
    if (ring_area2(outer) < 0)
        std::reverse(outer.begin(), outer.end());

    std::vector<int> ring;
    for (const point2& p : outer) {
        ring.push_back(int(out.points.size()));
        out.points.push_back(p);
    }

    // Holes run clockwise, and are bridged in from the rightmost one leftwards so that every
    // bridge sees only holes already merged (Eberly's ordering).
    std::vector<std::vector<int>> holes;
    std::vector<double> hole_max_x;
    for (const polygon_ring& h : holes_input) {
        polygon_ring hole = clean_ring(h, tolerance);
        if (hole.size() < 3) continue;
        if (ring_area2(hole) > 0)
            std::reverse(hole.begin(), hole.end());
        std::vector<int> idx;
        double max_x = -INFINITY;
        for (const point2& p : hole) {
            idx.push_back(int(out.points.size()));
            out.points.push_back(p);
            max_x = std::fmax(max_x, p.x);
        }
        holes.push_back(std::move(idx));
        hole_max_x.push_back(max_x);
    }
    std::vector<size_t> order(holes.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = i;
    std::sort(order.begin(), order.end(),
              [&](size_t a, size_t b) { return hole_max_x[a] > hole_max_x[b]; });
    for (size_t i : order)
        bridge_hole(ring, holes[i], out.points);

    const std::vector<point2>& pts = out.points;
    auto is_ear = [&](size_t i) {
        const size_t n = ring.size();
        const int ia = ring[(i + n - 1) % n], ib = ring[i], ic = ring[(i + 1) % n];
        const point2 &a = pts[ia], &b = pts[ib], &c = pts[ic];
        if (orient2(a, b, c) <= 0)
            return false;  // Reflex (or flat): cutting it would leave the polygon
        for (size_t k = 0; k < n; k++) {
            const int ik = ring[k];
            // Bridge edges duplicate corners, so compare positions, not just indices.
            const point2& p = pts[ik];
            if (ik == ia || ik == ib || ik == ic) continue;
            if ((p.x == a.x && p.y == a.y) || (p.x == b.x && p.y == b.y) ||
                (p.x == c.x && p.y == c.y)) continue;
            if (point_in_triangle(p, a, b, c))
                return false;
        }
        return true;
    };

    out.triangles.reserve(ring.size());
    size_t i = 0, since_last_cut = 0;
    while (ring.size() > 3) {
        const size_t n = ring.size();
        if (is_ear(i % n)) {
            const size_t at = i % n;
            out.triangles.push_back({ring[(at + n - 1) % n], ring[at], ring[(at + 1) % n]});
            ring.erase(ring.begin() + std::ptrdiff_t(at));
            since_last_cut = 0;
            // Stay put: the corner before the cut one may have just become an ear.
            i = at == 0 ? 0 : at - 1;
            continue;
        }
        i++;
        if (++since_last_cut > n) {
            // A full lap without an ear: self-intersecting or otherwise broken input. Drop the
            // flattest corner and carry on, rather than looping forever or losing the roof.
            size_t worst = 0;
            double worst_area = INFINITY;
            for (size_t k = 0; k < n; k++) {
                const double area = std::fabs(orient2(pts[ring[(k + n - 1) % n]], pts[ring[k]],
                                                      pts[ring[(k + 1) % n]]));
                if (area < worst_area) { worst_area = area; worst = k; }
            }
            ring.erase(ring.begin() + std::ptrdiff_t(worst));
            since_last_cut = 0;
            i = 0;
        }
    }
    if (ring.size() == 3 && orient2(pts[ring[0]], pts[ring[1]], pts[ring[2]]) > 0)
        out.triangles.push_back({ring[0], ring[1], ring[2]});

    return out;
}

// Total area of the triangles, for checks.
inline double triangles_area(const polygon_triangles& t) {
    double sum = 0;
    for (const auto& tri : t.triangles)
        sum += 0.5 * orient2(t.points[tri[0]], t.points[tri[1]], t.points[tri[2]]);
    return sum;
}

#endif
