#include "dem_source.h"

#include "image_io.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

#include "city/osm.h"
#include <vector>

#ifndef RT_DATA_DIR
#define RT_DATA_DIR "data"
#endif

#if defined(_MSC_VER)
#define popen _popen
#define pclose _pclose
#endif

namespace fs = std::filesystem;

const char* dem_attribution =
    "Elevation: AWS Terrain Tiles (Mapzen/Tilezen) from USGS 3DEP/SRTM/GMTED2010, EU-DEM, "
    "NOAA ETOPO1 and other sources; full credits in the README";

namespace {

constexpr const char* tile_url = "https://s3.amazonaws.com/elevation-tiles-prod/terrarium";
constexpr size_t max_tiles = 400;  // About 40 MB; a guard against a mistyped --extent

std::string tile_path(const std::string& cache, const tile_id& t) {
    return cache + "/terrarium/" + std::to_string(t.z) + "/" + std::to_string(t.x) + "/" +
           std::to_string(t.y) + ".png";
}

// Downloads one tile with curl. It ships with Windows 10+, macOS and every Linux, which keeps an
// HTTP library out of the build. The file is written under a temporary name and renamed when
// complete, so an interrupted download never leaves a broken tile in the cache.
bool download_tile(const std::string& cache, const tile_id& t, std::string& error) {
    const std::string path = tile_path(cache, t);
    const std::string part = path + ".part";
    const std::string url = std::string(tile_url) + "/" + std::to_string(t.z) + "/" +
                            std::to_string(t.x) + "/" + std::to_string(t.y) + ".png";

    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);

    // The URL is built from integers, and the cache path was checked for quotes.
    const std::string command = "curl -fsSL --retry 2 --connect-timeout 15 -o \"" + part + "\" \"" + url + "\"";
    if (std::system(command.c_str()) != 0) {
        fs::remove(part, ec);
        error = "download failed: " + url + " (is curl installed and the network up?)";
        return false;
    }
    fs::rename(part, path, ec);
    if (ec) {
        error = "could not save " + path + ": " + ec.message();
        return false;
    }
    return true;
}

bool fetch_region(dem_options& dem, int resolution, int thread_count, std::string& error) {
    if (dem.cache_dir.find('"') != std::string::npos) {
        error = "the tile cache path can't contain quotes";
        return false;
    }

    const geo_region& region = dem.region;
    const double spacing = region.extent_m / (resolution - 1);
    const int zoom = dem.zoom >= 0 ? dem.zoom : choose_zoom(region.lat, spacing);
    const std::vector<tile_id> tiles = tiles_covering(region, zoom);
    if (tiles.size() > max_tiles) {
        error = "the region needs " + std::to_string(tiles.size()) + " tiles at zoom " +
                std::to_string(zoom) + "; use a smaller --extent, --res or --zoom";
        return false;
    }

    std::vector<tile_id> missing;
    for (const tile_id& t : tiles)
        if (!fs::exists(tile_path(dem.cache_dir, t))) missing.push_back(t);

    std::fprintf(stderr, "DEM:     zoom %d (%.1f m/pixel), %zu tiles, %zu to download into %s/\n",
                 zoom, metres_per_pixel(region.lat, zoom), tiles.size(), missing.size(),
                 dem.cache_dir.c_str());

    // A handful of downloads at once; the server is fast and each tile is only ~100 KB.
    if (!missing.empty()) {
        std::atomic<size_t> next{0}, done{0};
        std::atomic<bool> failed{false};
        std::string first_error;
        std::atomic_flag error_taken = ATOMIC_FLAG_INIT;
        auto worker = [&] {
            for (size_t k; !failed && (k = next++) < missing.size();) {
                std::string e;
                if (!download_tile(dem.cache_dir, missing[k], e)) {
                    if (!error_taken.test_and_set()) first_error = e;
                    failed = true;
                }
                std::fprintf(stderr, "\rDEM:     downloaded %zu/%zu ", ++done, missing.size());
            }
        };
        std::vector<std::thread> pool;
        for (size_t k = 0; k < std::min<size_t>(8, missing.size()); k++) pool.emplace_back(worker);
        for (auto& t : pool) t.join();
        std::fprintf(stderr, "\n");
        if (failed) {
            error = first_error;
            return false;
        }
    }

    tile_mosaic mosaic(zoom);
    for (const tile_id& t : tiles) {
        int w = 0, h = 0;
        std::vector<uint8_t> rgb;
        const std::string path = tile_path(dem.cache_dir, t);
        if (!read_rgb_image(path, w, h, rgb, error))
            return false;
        if (w != dem_tile_size || h != dem_tile_size) {
            error = path + " is not a 256x256 tile; delete it to download it again";
            return false;
        }
        mosaic.add(t.x, t.y, decode_terrarium(rgb.data(), w, h));
    }

    auto grid = make_shared<dem_grid>();
    if (!sample_region(mosaic, region, resolution, *grid, thread_count)) {
        error = "the downloaded tiles don't cover the region";
        return false;
    }
    dem.grid = grid;
    return true;
}

bool load_bundled(dem_options& dem, const std::string& path, int resolution, std::string& error) {
    int w = 0, h = 0;
    std::vector<uint8_t> rgb;
    if (!read_rgb_image(path, w, h, rgb, error))
        return false;
    if (w != h || w < 2) {
        error = path + " should be a square Terrarium image";
        return false;
    }
    dem.grid = make_shared<dem_grid>(decode_terrarium(rgb.data(), w, h));
    std::fprintf(stderr, "DEM:     bundled %dx%d grid from %s\n", w, h, path.c_str());
    if (resolution > w)
        std::fprintf(stderr, "DEM:     note: --res %d is finer than the bundled data; add --download "
                             "for full detail\n", resolution);
    return true;
}

bool read_text(const std::string& path, std::string& text, std::string& error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "can't read " + path;
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    text = ss.str();
    return true;
}

constexpr const char* overpass_url = "https://overpass-api.de/api/interpreter";
constexpr double max_building_extent_m = 2000;  // Overpass etiquette, and triangles add up

// Downloads the region's buildings from the Overpass API into the cache, once per region.
// The public server sheds load with 429/502/504 when busy and asks clients to back off and
// retry, so this does, for up to about two minutes.
bool fetch_buildings(const dem_options& dem, std::string& path, std::string& error) {
    if (dem.osm_cache_dir.find('"') != std::string::npos) {
        error = "the OSM cache path can't contain quotes";
        return false;
    }
    char name[128];
    std::snprintf(name, sizeof name, "%.5f_%.5f_%.0fm.json", dem.region.lat, dem.region.lon,
                  dem.region.extent_m);
    path = dem.osm_cache_dir + "/" + name;
    if (fs::exists(path)) {
        std::fprintf(stderr, "OSM:     cached %s\n", path.c_str());
        return true;
    }

    std::error_code ec;
    fs::create_directories(dem.osm_cache_dir, ec);
    const std::string query_path = path + ".query";
    const std::string part = path + ".part";
    {
        std::ofstream q(query_path, std::ios::binary);
        q << overpass_query(dem.region);
    }

    // A generic client name: the server refuses curl's default one.
    const std::string command = "curl -sS --max-time 180 -A \"terrain-sun-studio/0.1\" "
                                "--data-urlencode \"data@" + query_path + "\" -o \"" + part +
                                "\" -w \"%{http_code}\" " + overpass_url;
    std::fprintf(stderr, "OSM:     asking the Overpass API for buildings...\n");
    int wait_s = 5;
    for (int attempt = 0; attempt < 6; attempt++) {
        std::string body, status_text;
        FILE* pipe = popen(command.c_str(), "r");
        if (pipe) {
            char buf[32];
            while (std::fgets(buf, sizeof buf, pipe)) status_text += buf;
            pclose(pipe);
        }
        const int status = std::atoi(status_text.c_str());
        std::string text;
        if (status == 200 && read_text(part, text, error) && !text.empty() && text[0] == '{') {
            fs::rename(part, path, ec);
            fs::remove(query_path, ec);
            if (ec) {
                error = "could not save " + path + ": " + ec.message();
                return false;
            }
            return true;
        }
        if (status != 429 && status != 502 && status != 503 && status != 504 && status != 0)
            break;  // Not a busy server: retrying won't help
        std::fprintf(stderr, "OSM:     server busy (HTTP %d); retrying in %d s\n", status, wait_s);
        std::this_thread::sleep_for(std::chrono::seconds(wait_s));
        wait_s *= 2;
    }
    fs::remove(part, ec);
    fs::remove(query_path, ec);
    error = std::string("the Overpass API didn't answer with buildings (") + overpass_url +
            "); try again later, or use a bundled --city";
    return false;
}

bool load_buildings(dem_options& dem, const std::string& bundled, std::string& error) {
    std::string path = bundled;
    if (bundled.empty() || dem.download || !fs::exists(bundled)) {
        if (dem.region.extent_m > max_building_extent_m) {
            error = "buildings need a smaller region: --extent 2 or less";
            return false;
        }
        if (!fetch_buildings(dem, path, error))
            return false;
    }

    std::string text;
    if (!read_text(path, text, error))
        return false;
    osm_buildings osm;
    if (!parse_overpass_buildings(text, osm)) {
        error = path + ": " + osm.error;
        return false;
    }
    int tagged = 0, levels = 0, guessed = 0;
    for (const auto& f : osm.footprints) {
        if (f.height_from == height_source::tagged) tagged++;
        else if (f.height_from == height_source::levels) levels++;
        else guessed++;
    }
    std::fprintf(stderr, "OSM:     %zu buildings from %s (heights: %d tagged, %d from levels, "
                         "%d guessed)\n", osm.footprints.size(), path.c_str(), tagged, levels, guessed);
    dem.footprints = make_shared<const std::vector<building_footprint>>(std::move(osm.footprints));
    return true;
}

}  // namespace


bool fetch_pvgis_climate(const dem_options& dem, sky_climate& climate, std::string& error) {
    if (dem.osm_cache_dir.find('"') != std::string::npos) {
        error = "the cache path can't contain quotes";
        return false;
    }
    char name[96];
    std::snprintf(name, sizeof name, "pvgis_%.3f_%.3f.json", dem.region.lat, dem.region.lon);
    const std::string path = dem.osm_cache_dir + "/" + name;
    if (!fs::exists(path)) {
        std::error_code ec;
        fs::create_directories(dem.osm_cache_dir, ec);
        // Satellite records reach 2020 in Europe, Africa and Asia (SARAH2) and 2015 in the
        // Americas (NSRDB); ask for six years and let the server fall back where it must.
        char url[256];
        const int last = std::fabs(dem.region.lon + 90) < 75 ? 2015 : 2020;
        std::snprintf(url, sizeof url,
                      "https://re.jrc.ec.europa.eu/api/v5_2/MRcalc?lat=%.4f&lon=%.4f&horirrad=1&d2g=1"
                      "&startyear=%d&endyear=%d&outputformat=json",
                      dem.region.lat, dem.region.lon, last - 5, last);
        const std::string part = path + ".part";
        std::fprintf(stderr, "Climate: asking PVGIS for the measured sunshine...\n");
        const std::string command = "curl -fsS --max-time 60 -A \"terrain-sun-studio/0.1\" -o \"" + part +
                                    "\" \"" + url + "\"";
        if (std::system(command.c_str()) != 0) {
            fs::remove(part, ec);
            error = std::string("PVGIS didn't answer (") + url + "); try again, or use --climate GHI,DHI";
            return false;
        }
        fs::rename(part, path, ec);
    }
    std::string text;
    if (!read_text(path, text, error)) return false;
    if (!parse_pvgis_monthly(text, climate, error)) {
        std::error_code ec;
        fs::remove(path, ec);  // Don't keep an error page in the cache
        return false;
    }
    return true;
}

bool load_dem(terrain_options& opts, int thread_count, std::string& error) {
    dem_options& dem = opts.dem;
    if (!dem.requested())
        return true;

    std::string bundled;
    if (!dem.place.empty()) {
        const place* p = find_place(dem.place.c_str());
        if (!p) {
            error = "unknown place: " + dem.place + " (known:";
            for (const place& k : known_places) error += std::string(" ") + k.name;
            error += ")";
            return false;
        }
        dem.label       = p->label;
        dem.region      = geo_region{p->lat, p->lon, p->extent_km * 1000};
        dem.snow_line_m = p->snow_line_m;
        dem.palette     = p->palette;
        bundled = std::string(RT_DATA_DIR) + "/places/" + p->name + ".png";
    } else if (!dem.city.empty()) {
        const city* c = find_city(dem.city.c_str());
        if (!c) {
            error = "unknown city: " + dem.city + " (known:";
            for (const city& k : known_cities) error += std::string(" ") + k.name;
            error += ")";
            return false;
        }
        dem.label       = c->label;
        dem.region      = geo_region{c->lat, c->lon, c->extent_km * 1000};
        dem.snow_line_m = 0;
        dem.palette     = terrain_palette::urban;
        dem.buildings   = true;
        dem.climate     = city_climate(*c);
        bundled = std::string(RT_DATA_DIR) + "/cities/" + c->name + ".png";
    } else {
        char label[96];
        std::snprintf(label, sizeof label, "%.4f, %.4f", dem.lat, dem.lon);
        dem.label  = label;
        dem.region = geo_region{dem.lat, dem.lon, dem.extent_km * 1000};
        dem.snow_line_m = 0;  // No way to know; the terrain gets no snow
        if (dem.buildings) dem.palette = terrain_palette::urban;
    }

    // Kilometre world units; the plain is left out because real terrain doesn't fade to a flat
    // base at its edges.
    opts.size  = dem.region.extent_m / 1000;
    opts.plain = false;

    const bool use_bundled = !bundled.empty() && !dem.download && fs::exists(bundled);
    if (use_bundled ? !load_bundled(dem, bundled, opts.resolution, error)
                    : !fetch_region(dem, opts.resolution, thread_count, error))
        return false;

    const auto [lo, hi] = dem.grid->range();
    std::fprintf(stderr, "DEM:     %s, %.1f km square, elevation %.0f to %.0f m\n",
                 dem.label.c_str(), opts.size, lo, hi);

    if (dem.buildings) {
        const std::string bundled_osm = dem.city.empty() ? std::string()
            : std::string(RT_DATA_DIR) + "/cities/" + dem.city + ".json";
        if (!load_buildings(dem, bundled_osm, error))
            return false;
    }

    if (!dem.save_path.empty()) {
        // Rounded to 0.25 m, far below the source data's metre-scale accuracy. Resampling makes
        // the encoding's lowest byte pure noise, and dropping it shrinks the PNG by a third.
        dem_grid rounded = *dem.grid;
        for (float& m : rounded.metres) m = std::round(m * 4.0f) / 4.0f;
        const std::vector<uint8_t> rgb = encode_terrarium(rounded);
        std::vector<rgb8> pixels(rgb.size() / 3);
        for (size_t k = 0; k < pixels.size(); k++)
            pixels[k] = rgb8{rgb[3*k], rgb[3*k + 1], rgb[3*k + 2]};
        if (!write_image(pixels, dem.grid->width, dem.grid->height, dem.save_path, error))
            return false;
        std::fprintf(stderr, "DEM:     saved the region as Terrarium PNG to %s\n", dem.save_path.c_str());
    }
    return true;
}
