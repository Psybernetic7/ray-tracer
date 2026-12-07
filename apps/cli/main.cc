#include "rtheader.h"

#include "geometry/bvh.h"
#include "geometry/hittable_list.h"
#include "lighting/solar.h"
#include "render/camera.h"
#include "render/framebuffer.h"
#include "render/renderer.h"

#include "analyze.h"
#include "cli_args.h"
#include "dem_source.h"
#include "image_io.h"
#include "scenes.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>


struct options {
    std::string scene             = "terrain";
    int         image_width       = 1200;
    int         samples_per_pixel = 500;
    int         threads           = 0;
    uint64_t    seed              = 1;
    bool        use_bvh           = true;
    bool        quiet             = false;
    bool        no_sun            = false;
    std::string output            = "image.png";

    // The sun for a date and time instead of --sun-elev/--sun-azim, at the terrain's latitude.
    double      day               = 0;      // --day N: 1 to 365; 0 = not given
    double      hour              = 12;     // --hour H: local solar time
    double      latitude          = 46.5;   // --lat D: for fractal terrain (real terrain has its own)
    int         animate_day       = 0;      // --animate DAY: a GIF from sunrise to sunset
    int         frames            = 36;     // --frames N

    terrain_options terrain;
};

static void print_usage() {
    std::cerr <<
        "Usage: rt-cli [options]            render a scene\n"
        "       rt-cli analyze [options]    sun-hours, solar energy and viewsheds (see rt-cli analyze --help)\n"
        "\n"
        "  --scene NAME   terrain | showcase (default terrain)\n"
        "  --width N      image width in pixels (default 1200)\n"
        "  --spp N        samples per pixel (default 500)\n"
        "  --threads N    worker threads, 0 = all hardware threads (default 0)\n"
        "  --seed N       random seed for the scene and render (default 1)\n"
        "  --no-bvh       intersect objects linearly instead of through a BVH\n"
        "  --quiet        don't print progress\n"
        "  --out PATH     output image, .png or .ppm (default image.png)\n"
        "  --no-sun       light with the sky alone, no sun or shadow rays\n"
        "\n"
        "Terrain scene options:\n" << terrain_usage <<
        "\n"
        "Sun by date and time (at the terrain's latitude):\n"
        "  --day N        day of the year, 1-365 (172 = 21 June)\n"
        "  --hour H       local solar time, 0-24 (default 12)\n"
        "  --lat D        latitude for fractal terrain (default 46.5)\n"
        "  --animate DAY  write an animated GIF (--out NAME.gif) of the day, sunrise to sunset\n"
        "  --frames N     frames in the animation (default 36)\n";
}

static bool parse_options(int argc, char* argv[], options& opts) {
    arg_cursor args(argc, argv, 1);
    while (!args.done()) {
        const std::string arg = args.next();
        bool ok = true;

        const parse_result terrain = parse_terrain_option(arg, args, opts.terrain);
        if (terrain == parse_result::ok) continue;
        if (terrain == parse_result::bad_value) ok = false;
        else if (arg == "--scene")   ok = args.value(opts.scene);
        else if (arg == "--width")   ok = args.read_int(opts.image_width, 1);
        else if (arg == "--spp")     ok = args.read_int(opts.samples_per_pixel, 1);
        else if (arg == "--threads") ok = args.read_int(opts.threads, 0);
        else if (arg == "--out")     ok = args.value(opts.output);
        else if (arg == "--no-bvh")  opts.use_bvh = false;
        else if (arg == "--quiet")   opts.quiet = true;
        else if (arg == "--no-sun")  opts.no_sun = true;
        else if (arg == "--day")     ok = args.read_real(opts.day) && opts.day >= 1 && opts.day <= 366;
        else if (arg == "--hour")    ok = args.read_real(opts.hour) && opts.hour >= 0 && opts.hour <= 24;
        else if (arg == "--lat")     ok = args.read_real(opts.latitude) && std::fabs(opts.latitude) <= 90;
        else if (arg == "--animate") ok = args.read_int(opts.animate_day, 1) && opts.animate_day <= 366;
        else if (arg == "--frames")  ok = args.read_int(opts.frames, 2);
        else if (arg == "--seed") {
            long long n = 0;
            ok = args.value(n);
            opts.seed = uint64_t(n);
        }
        else if (arg == "--help") {
            print_usage();
            std::exit(0);
        }
        else {
            std::cerr << "Invalid argument: " << arg << "\n";
            return false;
        }

        if (!ok) {
            std::cerr << "Invalid value for " << arg << "\n";
            return false;
        }
    }

    if (opts.scene != "terrain" && opts.scene != "showcase") {
        std::cerr << "Unknown scene: " << opts.scene << "\n";
        return false;
    }

    const bool gif_out = opts.output.size() >= 4 &&
                         opts.output.compare(opts.output.size() - 4, 4, ".gif") == 0;
    if ((opts.animate_day > 0) != gif_out) {
        std::cerr << (gif_out ? "A .gif output needs --animate DAY\n"
                              : "--animate writes a .gif: use --out NAME.gif\n");
        return false;
    }

    opts.terrain.terrain.seed = opts.seed;
    return true;
}

// A sun lower in the sky is dimmer and warmer: its light crosses more atmosphere. Scaled so the
// look at the default 19 degrees matches the fixed sun of a still render.
static color sun_light_at(double elevation) {
    const double t = std::fmin(std::fmax(elevation / 45.0, 0.0), 1.0);
    const color tint = (1 - t) * color(1.0, 0.80, 0.60) + t * color(1.0, 0.96, 0.90);
    const double strength = clear_sky_dni(elevation) / clear_sky_dni(19.0);
    return tint * 7.5 * std::fmin(strength, 1.3);
}

// Renders the day from just after sunrise to just before sunset into an animated GIF. The scene
// and its BVH are built once; between frames only the sun moves.
static int render_animation(const options& opts, camera& cam, const hittable& world,
                            framebuffer& fb, double latitude) {
    double sunrise, sunset;
    if (!sunrise_sunset(latitude, opts.animate_day, sunrise, sunset)) {
        std::fprintf(stderr, "The sun doesn't rise on day %d at latitude %.2f\n",
                     opts.animate_day, latitude);
        return 1;
    }
    // Stay a quarter of an hour clear of the horizon, where the light is all shadow.
    const double first = sunrise + 0.25, last = sunset - 0.25;
    const int frames = opts.frames;

    std::string error;
    animated_gif gif;
    if (!gif.open(opts.output, fb.width(), fb.height(), 12, error)) {
        std::cerr << error << "\n";
        return 1;
    }

    renderer r;
    r.thread_count = opts.threads;
    r.seed = opts.seed;

    auto start = std::chrono::steady_clock::now();
    for (int f = 0; f < frames; f++) {
        const double hour = first + (last - first) * f / (frames - 1);
        const solar_position sun = sun_position(latitude, opts.animate_day, hour);
        cam.sun.direction = sun.direction;
        cam.sun.intensity = sun_light_at(sun.elevation);
        fb.clear();
        r.render_pass(cam, world, fb, opts.samples_per_pixel);
        if (!gif.add(fb)) {
            std::cerr << "\nfailed to add a frame to " << opts.output << "\n";
            return 1;
        }
        if (!opts.quiet)
            std::fprintf(stderr, "\rFrame %d/%d (%05.2f h, sun %.1f deg) ", f + 1, frames, hour,
                         sun.elevation);
    }
    gif.close();
    std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
    std::fprintf(stderr, "\rAnimated day %d, %05.2f to %05.2f h solar time, %d frames of %dx%d at "
                         "%d spp in %.1f s -> %s\n", opts.animate_day, first, last, frames,
                 fb.width(), fb.height(), opts.samples_per_pixel, elapsed.count(),
                 opts.output.c_str());
    if (opts.terrain.dem.loaded())
        std::fprintf(stderr, "%s\n", dem_attribution);
    if (opts.terrain.dem.has_buildings())
        std::fprintf(stderr, "%s\n", osm_attribution);
    return 0;
}

int main(int argc, char* argv[]) {
    if (argc > 1 && std::string(argv[1]) == "analyze")
        return run_analyze(argc, argv);

    options opts;
    if (!parse_options(argc, argv, opts)) {
        print_usage();
        return 1;
    }

    std::string error;
    if (opts.scene == "terrain" && !load_dem(opts.terrain, opts.threads, error)) {
        std::cerr << error << "\n";
        return 1;
    }

    // The latitude the sun is computed for: the real terrain's own, else --lat.
    const double latitude = opts.terrain.dem.loaded() ? opts.terrain.dem.region.lat : opts.latitude;
    if (opts.day > 0 && opts.animate_day == 0) {
        const solar_position sun = sun_position(latitude, opts.day, opts.hour);
        if (sun.elevation <= 0) {
            std::fprintf(stderr, "The sun is below the horizon on day %g at %g h (latitude %.2f)\n",
                         opts.day, opts.hour, latitude);
            return 1;
        }
        opts.terrain.sun_elevation = sun.elevation;
        opts.terrain.sun_azimuth   = sun.azimuth;
        if (!opts.quiet)
            std::fprintf(stderr, "Sun:     day %g, %05.2f h solar time at %.2f N: elevation %.1f, "
                                 "azimuth %.1f\n", opts.day, opts.hour, latitude, sun.elevation,
                         sun.azimuth);
    }

    camera cam;
    seed_random(opts.seed);

    auto build_start = std::chrono::steady_clock::now();
    hittable_list scene = opts.scene == "terrain" ? terrain_scene(cam, opts.terrain)
                                                  : showcase_scene(cam);
    if (opts.no_sun)
        cam.sun.enabled = false;

    cam.image_width = opts.image_width;
    cam.initialize();

    shared_ptr<hittable> world = opts.use_bvh ? shared_ptr<hittable>(make_shared<bvh_node>(scene))
                                              : make_shared<hittable_list>(scene);
    std::chrono::duration<double> build_elapsed = std::chrono::steady_clock::now() - build_start;

    if (!opts.quiet) {
        std::fprintf(stderr, "Scene: %s, %zu primitives, built in %.2f s\n",
                     opts.scene.c_str(), scene.objects.size(), build_elapsed.count());
    }

    framebuffer fb(cam.image_width, cam.height());

    if (opts.animate_day > 0)
        return render_animation(opts, cam, *world, fb, latitude);

    renderer r;
    r.thread_count = opts.threads;
    r.seed = opts.seed;
    if (!opts.quiet) {
        r.on_progress = [](int done, int total) {
            std::fprintf(stderr, "\rTiles: %d/%d ", done, total);
        };
    }

    auto start = std::chrono::steady_clock::now();
    r.render_pass(cam, *world, fb, opts.samples_per_pixel);
    std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;

    if (!write_image(fb, opts.output, error)) {
        std::cerr << "\n" << error << "\n";
        return 1;
    }

    std::fprintf(stderr, "\rRendered %dx%d at %d spp in %.2f s -> %s\n",
                 fb.width(), fb.height(), fb.samples_per_pixel(), elapsed.count(), opts.output.c_str());
    if (opts.terrain.dem.loaded())
        std::fprintf(stderr, "%s\n", dem_attribution);
    if (opts.terrain.dem.has_buildings())
        std::fprintf(stderr, "%s\n", osm_attribution);
    return 0;
}
