#ifndef SOLAR_YIELD_H
#define SOLAR_YIELD_H

#include "rtheader.h"
#include "analysis/analysis_grid.h"
#include "analysis/horizon_map.h"
#include "analysis/scalar_map.h"
#include "analysis/sun_hours.h"
#include "lighting/climate.h"
#include "parallel.h"

#include <string>
#include <vector>


// What a solar installer quotes from: the yearly energy on a surface from the sun's disk
// (beam) and from the rest of the sky (diffuse), and how much of it the surroundings take away.
//
// Everything here comes from the horizon map. The beam is a skyline lookup per sun position,
// as for sun-hours. The diffuse light needs the share of the sky a surface sees, and the
// skyline already says, direction by direction, where the sky starts. So once the horizon map
// exists, the whole analysis below costs no rays at all.
//
// The clear-sky models (Meinel for the beam, Liu-Jordan for diffuse) give the shape of each day
// and the direction the light comes from. Their totals are an upper bound for a real, cloudy
// year: about 40% too high in Vienna. Given a place's measured climate (sky_climate), each
// month's beam and diffuse parts are scaled to match it, so the totals become realistic while
// the geometry still decides what each surface gets. Light reflected off the ground and off
// other buildings is approximated the textbook way: the surface sees the ground below its own
// horizon, (1 - cos tilt) / 2 of its view, lit by the open level ground's yearly light. That
// term is zero on flat roofs and grows with tilt.

// Which way a surface faces. Compass azimuth, 180 = due south; tilt from horizontal.
inline vec3 panel_normal(double tilt_degrees, double azimuth_degrees) {
    const double tilt = degrees_to_radians(tilt_degrees);
    const double az = degrees_to_radians(azimuth_degrees);
    const double east  = std::sin(tilt) * std::sin(az);
    const double north = std::sin(tilt) * std::cos(az);
    return unit_vector(vec3(east, std::cos(tilt), -north));  // North is -z
}

// The surface whose yield is measured at each cell.
struct surface_orientation {
    bool   panels  = false;  // false: the surface itself (ground, roof); true: a tilted panel
    double tilt    = 30;     // Degrees from horizontal
    double azimuth = 180;    // Compass degrees the panel faces
    double albedo  = 0.2;    // How much light the ground reflects: 0.2 is the usual figure for
                             // mixed paving and grass, fresh snow is about 0.8

    vec3 normal(const vec3& surface) const { return panels ? panel_normal(tilt, azimuth) : surface; }
};

// The sky view factor: the fraction of a fully open sky's diffuse light that a surface with
// normal `n` receives, under an isotropic sky (uniformly bright, the textbook model), when the
// skyline in each of `count` compass directions stands `skylines[d]` degrees high. 1 for a
// level surface under open sky; (1 + cos tilt) / 2 for an open tilted one.
//
// The sky is cut into one wedge per direction. Within a wedge, at elevation theta, a sky patch
// lies along w = (cos theta sin phi, sin theta, cos theta cos phi) in east/up/north and
// contributes (n . w) cos theta d(theta) d(phi) / pi. With n . w = a sin theta + b cos theta,
// the integral over theta from the skyline L to the zenith has a closed form:
//     a cos^2(L) / 2 + b (pi/4 - L/2 - sin(2L)/4).
// Below the angle where n . w turns negative the sky is behind the surface, so L is raised to
// that angle too.
inline double sky_view_factor(const vec3& n, const float* skylines, int count) {
    const double up = n.y(), east = n.x(), north = -n.z();
    const double wedge = 2 * pi / count;
    double total = 0;
    for (int d = 0; d < count; d++) {
        const double phi = wedge * d;  // Compass azimuth of direction d, as the horizon map has it
        const double a = up;
        const double b = east * std::sin(phi) + north * std::cos(phi);
        double lower = degrees_to_radians(double(skylines[d]));
        if (a <= 0) {
            if (b <= 0) continue;  // Faces away from this whole wedge of sky
        } else if (b < 0) {
            lower = std::fmax(lower, std::atan(-b / a));
        }
        if (lower >= pi / 2) continue;
        total += a * std::cos(lower) * std::cos(lower) / 2
               + b * (pi / 4 - lower / 2 - std::sin(2 * lower) / 4);
    }
    return std::fmax(0.0, total * wedge / pi);
}

// Scale factors that turn each sample's clear-sky beam and diffuse light into the climate's:
// for every month, the measured beam (global minus diffuse) over the clear sky's beam on open
// level ground, and the same for diffuse. All 1 without a climate.
struct climate_scale {
    std::vector<double> beam, diffuse;  // One per sample
};

inline climate_scale scale_to_climate(const std::vector<sun_sample>& samples, const sky_climate& climate) {
    climate_scale k{std::vector<double>(samples.size(), 1.0), std::vector<double>(samples.size(), 1.0)};
    if (!climate.known) return k;

    // The clear sky's beam and diffuse on open level ground, month by month.
    double clear_beam[12] = {}, clear_diffuse[12] = {};
    for (const sun_sample& s : samples) {
        const int m = climate.yearly_only ? 0 : month_of_day(s.day);
        clear_beam[m] += s.hours * s.dni * std::fmax(0.0, s.direction.y());
        clear_diffuse[m] += s.hours * s.dhi;
    }
    double beam_factor[12], diffuse_factor[12];
    for (int m = 0; m < 12; m++) {
        const double measured_beam = std::fmax(0.0, climate.ghi[m] - climate.dhi[m]);
        beam_factor[m] = clear_beam[m] > 0 ? measured_beam / clear_beam[m] : 0;
        diffuse_factor[m] = clear_diffuse[m] > 0 ? climate.dhi[m] / clear_diffuse[m] : 0;
    }
    for (size_t s = 0; s < samples.size(); s++) {
        const int m = climate.yearly_only ? 0 : month_of_day(samples[s].day);
        k.beam[s] = beam_factor[m];
        k.diffuse[s] = diffuse_factor[m];
    }
    return k;
}

// The yearly totals at every cell, all in kWh/m^2 except where noted.
struct solar_maps {
    scalar_map beam;      // From the sun's disk, where the skyline lets it through
    scalar_map diffuse;   // From the visible sky, plus light reflected off the ground
    scalar_map global;    // beam + diffuse
    scalar_map unshaded;  // What global would be with nothing around: the same surface, open sky
    scalar_map sky_view;  // Sky view factor, 0..1
    scalar_map access;    // Solar access: global / unshaded, 0..1. 1 - access is the shading loss
};

inline solar_maps solar_from_horizons(const analysis_grid& grid, const horizon_map& horizons,
                                      const std::vector<sun_sample>& samples,
                                      const surface_orientation& surface,
                                      const sky_climate& climate = {}, int thread_count = 0) {
    const int w = grid.width(), h = grid.height();
    const double nan = std::nan("");
    solar_maps out{scalar_map(w, h, nan), scalar_map(w, h, nan), scalar_map(w, h, nan),
                   scalar_map(w, h, nan), scalar_map(w, h, nan), scalar_map(w, h, nan)};

    // Every cell looks up the same azimuths, so find each sample's pair of directions once.
    std::vector<int> bins(samples.size());
    std::vector<double> fractions(samples.size());
    for (size_t s = 0; s < samples.size(); s++)
        horizons.locate(samples[s].azimuth, bins[s], fractions[s]);

    // Each sample's beam energy per unit of facing, with the climate's correction folded in.
    const climate_scale k = scale_to_climate(samples, climate);
    std::vector<double> beam_weight(samples.size());
    for (size_t s = 0; s < samples.size(); s++)
        beam_weight[s] = samples[s].hours * samples[s].dni * k.beam[s];

    // The diffuse light a level surface gets from an open sky in a year: the same for every
    // cell, which then takes its share through its sky view factor.
    double open_diffuse = 0;
    for (size_t s = 0; s < samples.size(); s++)
        open_diffuse += samples[s].hours * samples[s].dhi * k.diffuse[s];

    // The light open level ground gets in a year: what the ground reflects onto tilted surfaces.
    double level_global = open_diffuse;
    for (size_t s = 0; s < samples.size(); s++)
        level_global += beam_weight[s] * std::fmax(0.0, samples[s].direction.y());

    const int directions = horizons.directions();
    const std::vector<float> open_sky(size_t(directions), 0.0f);

    parallel_for(h, thread_count, [&](int y) {
        std::vector<float> skyline(static_cast<size_t>(directions));
        for (int x = 0; x < w; x++) {
            if (!grid.valid(x, y)) continue;
            const vec3 n = surface.normal(grid.normal(x, y));

            double beam = 0, open_beam = 0;
            for (size_t s = 0; s < samples.size(); s++) {
                const double facing = dot(n, samples[s].direction);
                if (facing <= 0) continue;  // The sun is behind the surface
                const double energy = beam_weight[s] * facing;
                open_beam += energy;
                const double top = lerp(horizons.elevation(x, y, bins[s]),
                                        horizons.elevation(x, y, (bins[s] + 1) % directions),
                                        fractions[s]);
                if (samples[s].elevation > top)
                    beam += energy;
            }

            for (int d = 0; d < directions; d++)
                skyline[size_t(d)] = float(horizons.elevation(x, y, d));
            const double svf = sky_view_factor(n, skyline.data(), directions);
            const double open_svf = sky_view_factor(n, open_sky.data(), directions);

            // Reflected light, from the part of the view below the surface's own horizon (zero
            // for a level surface). Counted as diffuse: it arrives from a wide spread of angles.
            const double reflected = surface.albedo * level_global * std::fmax(0.0, 1 - open_svf);
            const double diffuse = svf * open_diffuse + reflected;
            const double unshaded = open_beam + open_svf * open_diffuse + reflected;
            out.beam.at(x, y) = beam;
            out.diffuse.at(x, y) = diffuse;
            out.global.at(x, y) = beam + diffuse;
            out.unshaded.at(x, y) = unshaded;
            out.sky_view.at(x, y) = svf;
            out.access.at(x, y) = unshaded > 0 ? std::fmin(1.0, (beam + diffuse) / unshaded) : nan;
        }
    });
    return out;
}

#endif
