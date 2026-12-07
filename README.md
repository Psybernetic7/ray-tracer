# Terrain & Sun Studio

[![CI](https://github.com/Psybernetic7/ray-tracer/actions/workflows/ci.yml/badge.svg)](https://github.com/Psybernetic7/ray-tracer/actions/workflows/ci.yml)
[![Web app](https://github.com/Psybernetic7/ray-tracer/actions/workflows/pages.yml/badge.svg)](https://github.com/Psybernetic7/ray-tracer/actions/workflows/pages.yml)

A multithreaded ray tracer written in C++ that works out how much sun reaches the ground, from a
mountain range down to a single roof. It generates fractal terrain or loads real elevation data
for any place on Earth, raises the buildings from OpenStreetMap on top of it, and traces the sun
through a whole year: how many hours of direct sun each slope and roof gets, how much solar energy
lands on it, and what solar panels on each building would produce. The estimate is calibrated to
measured sunshine and checked against the EU's reference tool, PVGIS. It runs as a command-line
tool and, compiled to WebAssembly, as an interactive app in the browser.

**[▶ Try it in your browser](https://psybernetic7.github.io/ray-tracer/)**: nothing to install;
every pixel is traced on your own CPU, on all of its cores.

![A day of building shadows in Vienna's old town](docs/vienna-shadows.gif)

*21 June in Vienna's old town, sunrise to sunset: 273 buildings from OpenStreetMap standing on
real elevation data around St. Stephen's Cathedral, rendered by `rt-cli --city vienna --animate 172`.*

## Highlights

- **A solar estimate for every roof:** usable roof area, solar access, kWh/m² and megawatt-hours
  a year for each building in a city block, ranked, with the reasons a number might mislead
  (heritage-listed, pitched roof, guessed height) written next to it
- **Checked against PVGIS:** with measured monthly sunshine, an open flat roof in Vienna gets
  exactly PVGIS's 1,281 kWh/m² a year, and a 35° panel comes within 2.7% of it
- **Mountains and rooftops, one engine:** buildings are pushed straight up from the real terrain,
  so a city is still a heightfield and every optimisation built for mountains still holds
- **Horizon maps make a year of sun cheap:** measuring each point's skyline once turns every sun
  position into a table lookup, 40× faster than brute force at fine sampling and within 1% of it
- **40× faster than where it started:** a bounding volume hierarchy and a tile renderer on every
  core take the original sphere scene from 25.1 s to 0.62 s
- **Real data, no GIS library:** elevation tiles, OpenStreetMap buildings with their courtyards
  and building parts, and PVGIS climate records are all read by the project's own code
- **One engine, two front ends:** the C++ core has no file or network code in it, so the same
  headers build a native CLI and a WebAssembly module of under 300 KB that runs at about half
  native speed
- **Tested and deployed by CI:** 81 unit tests and five end-to-end runs on Ubuntu and Windows for
  every push, and every push to `main` republishes the browser app

## Contents

- [From mountains to rooftops](#from-mountains-to-rooftops)
- [How it works](#how-it-works)
- [Quick start](#quick-start)
- [Features](#features)
- [Browser app](#browser-app)
- [Command line](#command-line)
- [What the estimate doesn't know](#what-the-estimate-doesnt-know)
- [Performance](#performance)
- [Architecture](#architecture)
- [Building and testing](#building-and-testing)
- [Project structure](#project-structure)
- [Roadmap](#roadmap)
- [Data credits](#data-credits)

## From mountains to rooftops

The project began as terrain: fractal mountains, then real ones, and maps of how many hours of
sun each slope gets in a year. Then someone who sells solar panels looked at it and pointed out
what their industry actually needs. Mountains rarely matter to a roof. The building across the
street does.

That is the same question at a smaller scale. "Is anything between this point and the sun?" is
answered by the same shadow ray whether the obstacle is a ridge 5 km away or a wall 20 m away. So
the engine was extended rather than rewritten:

| | Mountains | Rooftops |
| --- | --- | --- |
| **Scene** | A heightfield from noise or elevation tiles | The same, plus OpenStreetMap footprints extruded to their heights |
| **Scale** | 10–30 km, 30 m data | 400–500 m, about 1 m per cell |
| **Skyline** | 64 compass directions | 128: a building's edge is far sharper than a ridge |
| **Light** | The sun's direct beam | Beam, diffuse sky light and light reflected off the ground, since a street sees little sky |
| **Surface** | The ground as it slopes | Roofs as they lie, or panels at any tilt and direction |
| **Sky** | Clear every day | Calibrated month by month to measured sunshine |
| **Answer** | Sun-hours and kWh/m² per cell | All that, plus usable area, kWp and MWh a year per building |

The key constraint was keeping the horizon-map optimisation, which needs the scene to be a
heightfield. Buildings are therefore extruded all the way down into the ground, so nothing
overhangs; [ADR 4](docs/adr/0004-horizon-maps-for-cities.md) explains why that holds and what it
costs.

| Sun-hours on fractal mountains | Solar energy on Vienna's roofs |
| --- | --- |
| ![Sun-hours map of the fractal terrain](docs/sun-hours-map.png) | ![Solar energy map of Vienna's old town](docs/vienna-solar-map.png) |
| Hours of direct sun per year over 10 km of mountains. | Solar energy in kWh/m² a year over 400 m of Vienna, calibrated to measured sunshine. Half the roof area gets at least 1,262 of the 1,281 an open roof would; the median street cell gets 403. |

## How it works

1. **Load a place.** Layers of smooth random noise make a fractal landscape from a seed, or public
   elevation tiles fill the grid from a real place. For a city, the buildings come from
   OpenStreetMap: their outlines, courtyards and heights.
2. **Turn it into triangles.** Each square of the grid becomes two triangles. Each building
   outline is cut into triangles for its roof and given a wall along every edge, then seated on
   the lowest ground beneath it. Everything goes into one bounding volume hierarchy, so a ray only
   has to test a handful of the half-million triangles.
3. **Render it.** For every pixel, rays are traced from the camera into the scene. Where one hits
   a surface, a second ray is aimed at the sun: if anything blocks it, that spot is in shadow.
4. **Measure every point's skyline.** For each cell of an analysis grid, find how high the horizon
   rises in every compass direction. That skyline answers every later question about the sky
   without another ray. Is the sun above it at 9:15 on 3 March? How much of the sky can this
   spot see?
5. **Add up a year.** Step the sun through a year, over 2,500 positions, and add up what each cell
   receives: the direct beam where the sun clears the skyline, diffuse light from the patch of sky
   it can see, and light reflected off the ground. Scale it to the place's measured sunshine, month
   by month.
6. **Report per roof.** Group the cells by building and keep the parts of each roof that get at
   least 80% of their unshaded sun. Turn that into panels, kilowatts peak and kilowatt-hours a year.
7. **Run it anywhere.** The engine does no file or network I/O of its own. The command line wraps
   it with files and downloads; the browser app wraps it with a Web Worker and a page.

## Quick start

```bash
cmake -S . -B build -G Ninja && cmake --build build
ctest --test-dir build                                                # 81 unit tests + 5 end-to-end runs

./build/rt-cli --city vienna --day 172 --hour 9 --width 800 --spp 32 --out vienna.png
./build/rt-cli --city vienna --animate 172 --width 480 --spp 8 --out day.gif   # a day of shadows
./build/rt-cli analyze --city vienna --mode solar --width 800 --spp 32         # per-roof estimate
./build/rt-cli --place matterhorn --width 600 --spp 32 --out mh.png   # a real mountain, offline
./build/rt-cli analyze --width 600 --spp 32 --out sun.png             # sun-hours on fractal terrain
```

The solar run writes `solar.png` (the 3D render), `solar-map.png` (a top-down map), `solar.csv`
(every cell) and `solar-roofs.csv` (every roof), and prints the five best roofs.

On Windows the program is `.\build\rt-cli.exe`. Rendered images, GIFs and CSV files written to the
repository root are ignored by git. To run the browser app locally, see
[Browser app](#run-it-locally).

## Features

### Cities

- **OpenStreetMap buildings:** footprints fetched from the [Overpass API](https://overpass-api.de/), with a user agent and backoff when the server is busy, and cached on disk; or one of three bundled city blocks that work offline
- **Heights the way OSM's 3D renderers read them:** the `height` tag (in metres or feet), else `building:levels` × 3 m plus roof levels, else a default for the building type. Building parts replace their outline, so a tower on a podium gets both heights. Each building records where its height came from
- **Polygons with courtyards:** outlines are cleaned, clipped to the square (Sutherland–Hodgman) and ear-clipped into triangles, with holes bridged into the outer ring first
- **Buildings on real ground:** each block stands on the lowest terrain under it, so it sits into a slope, and the city's ground is smoothed over 4 m so the elevation data's 0.25 m steps don't show as terraces
- **Every hit knows its building:** roof triangles carry the building's id through the BVH to the hit record, so analysis cells, the map overlay and mouse picks all know which roof they are on
- **Shadows by date and time:** the sun for any day of the year and hour at the city's latitude, and an animated GIF of a whole day from sunrise to sunset

### Solar estimate

- **Three kinds of light:** the direct beam (Meinel's clear-sky model), diffuse light from the sky (Liu–Jordan) and light reflected off the ground (albedo 0.2)
- **Sky view from the skyline:** how much of the sky each spot can see comes from its horizon map in closed form, one wedge per compass direction, so diffuse light costs no extra rays. It matches a Monte Carlo estimate to within 2%
- **Roofs or panels:** measure on the surface as it lies, or on panels at any tilt and facing any direction
- **Solar access:** what a spot receives as a share of what it would receive with nothing around it, from the same pass; 1 − access is the loss to shade
- **Measured climate:** each bundled city carries its monthly global and diffuse irradiation from PVGIS, and the beam and diffuse light are scaled to it month by month. The CLI can fetch the records for any place
- **Per-roof report:** roof area, usable area (cells with at least 80% solar access), mean access, kWh/m², kWp (70% panel coverage at 20% efficiency) and kWh a year (80% performance ratio). Every assumption can be changed. Building parts are merged into one roof, and every row links back to its OpenStreetMap object
- **Honest notes:** each roof is flagged when it is heritage-listed, tagged as pitched but modelled flat, has a guessed height, or is cut off at the edge of the area. Vienna's top-ranked "roof" is St. Stephen's Cathedral, and the report says why that number shouldn't be quoted
- **Clean roof edges:** map colours are interpolated only between cells on the same building, so a roof's colour doesn't bleed into the street below it

### Terrain

- **Fractal terrain from a seed:** seeded gradient noise summed into fBm for rolling ground and into a ridged multifractal for sharp crests, blended by a single `--ridge` dial
- **Domain warping:** the sample point is displaced by a second noise field, so ridges bend and branch instead of running straight
- **Heightfield meshing:** the height grid becomes two triangles per cell with shared vertex normals for smooth shading, and goes straight into the existing BVH
- **Shading by slope and height:** grass on gentle low ground, bare rock where the slope is too steep to hold soil, snow on high ground that is flat enough to keep it, with no textures involved

### Real places

- **Real elevation data:** AWS Open Data [Terrain Tiles](https://registry.opendata.aws/terrain-tiles/) in the Terrarium format, where height is encoded in a PNG's colour, so a plain image decoder reads them and no GIS library is needed, in the CLI or in the browser
- **Any square of the Earth:** latitude and longitude become Web Mercator tile coordinates; the tiles are downloaded once, stitched seamlessly and resampled onto a grid that is square in metres
- **Automatic detail level:** the tile zoom is picked so the data is at least as fine as the grid it fills, and no finer
- **Bundled places:** the Grand Canyon, the Matterhorn and Mount Fuji ship with the repository, so they render and analyse offline and in CI
- **Relief-model framing:** a cut-out of real terrain is rendered as a solid block with earth-coloured sides, with a real snow line and a desert palette where it fits

### Sun and visibility analysis

- **Solar position:** NOAA's equations give the sun's direction for any latitude, day and time, checked against known values such as London's 62° midsummer noon sun
- **Annual sun-hours:** for every cell of a grid, add up the hours it can see the sun across a sampled year
- **Horizon maps:** measure each cell's skyline once, and every sun position after that is a table lookup instead of a ray. The answer is checked against brute force, which casts a ray per cell per sun position
- **Viewsheds:** everything visible from an observer, one ray per cell
- **Three outputs per analysis:** a 3D render with the result painted on, a flat top-down map with relief shading, and the raw values as CSV for a spreadsheet, pandas or a GIS
- **Perceptually uniform colormaps:** viridis and inferno

### Renderer

- **Triangles and spheres:** Möller–Trumbore triangle intersection with interpolated normals; the original diffuse, metal and glass sphere scene still renders
- **Directional sun with shadow rays:** the sun is sampled directly at every diffuse hit (next-event estimation), and its 0.265° disk gives soft-edged shadows
- **Any-hit shadow queries:** `occluded()` stops at the first blocker instead of searching for the nearest one
- **Bounding volume hierarchy (BVH):** rays skip whole groups of objects whose bounding box they miss
- **Multithreaded tile renderer:** the image is split into 32×32 tiles that worker threads pull from a shared counter
- **Reproducible renders:** the random generator is reseeded per tile, so the same seed gives the same image on any number of threads
- **Progressive rendering:** samples accumulate across passes, so an image can be refined over time
- **Camera:** field of view, look-from and look-at, depth of field; antialiasing and gamma correction; PNG, PPM and animated GIF output

## Browser app

**[Open the app](https://psybernetic7.github.io/ray-tracer/)**

![The browser app showing solar energy on Vienna's roofs, with one roof's estimate open](docs/web-roofs.png)

*Vienna in Energy mode, traced in Chrome on 16 threads. One roof's estimate is open, and the best
roofs in the area are ranked on the right.*

### Using it

- **Terrain:** generate a fractal range, open a bundled place or city, or pick "Anywhere on
  Earth" and enter a latitude and longitude. Tick *Buildings from OpenStreetMap* to raise the
  buildings in any area up to 2 km across
- **Show:** *Light* for the scene under the sun at a chosen date and time, with a button that
  plays the day; *Sun-hours* for the yearly hours of direct sun; *Energy* for kWh/m² a year;
  *Access* for the share of sun each spot keeps; *Viewshed* to see what is visible from a red
  marker, which you move by clicking
- **Roofs:** in Energy or Access, click a building for its estimate. *Best roofs* ranks every
  roof in the area and downloads them as CSV. *Measure on* switches between roofs as they lie and
  tilted panels
- **Camera:** drag to orbit, scroll or pinch to zoom, or use the arrow keys
- **Read-out:** hover for the value, elevation, coordinates and building under the cursor
- **Under the hood:** the panel at the bottom shows the thread count, triangle count, ray counts
  and how long each step took

![The browser app showing Mount Everest from downloaded elevation tiles](docs/web-app.png)

*Mount Everest, 20 km square, downloaded and ray-traced in the browser.*

### How it is built

The app lives in [apps/web/](apps/web/) and has four layers:

1. **[studio.h](apps/web/native/studio.h):** a C++ session class that keeps the scene, camera,
   sun and analysis between calls, and redoes only what a change affects. Moving the camera
   keeps the mesh. Changing the latitude, the panel tilt or the mode keeps the horizon map. It is
   plain C++, so the unit tests drive it without a browser.
2. **[bindings.cc](apps/web/native/bindings.cc):** a thin
   [embind](https://emscripten.org/docs/porting/connecting_cpp_and_javascript/embind.html) layer
   that exposes the session to JavaScript. Elevation PNGs are decoded here with stb_image rather
   than by the browser, whose colour management could change the heights the colours encode.
3. **[worker.ts](apps/web/src/worker.ts):** a Web Worker that loads the WebAssembly module, runs
   the progressive render loop, and downloads elevation tiles and OpenStreetMap buildings, so the
   page never freezes.
4. **[main.ts](apps/web/src/main.ts):** the page: controls, camera interaction, the roof card and
   the ranked list. It talks to the worker only through the messages in
   [protocol.ts](apps/web/src/protocol.ts).

Threads in WebAssembly share memory through `SharedArrayBuffer`, which browsers only allow on a
page served with two cross-origin isolation headers. The dev server sends them; GitHub Pages
can't, so [coi-serviceworker.js](apps/web/public/coi-serviceworker.js) adds them from a service
worker and reloads the page once. Where that isn't possible, the app loads the single-threaded
module instead.

### Run it locally

You need the [Emscripten SDK](https://emscripten.org/docs/getting_started/downloads.html)
(4.0.10, the version CI uses) activated in your shell, plus Node.js and Ninja:

```bash
cd apps/web
npm install
npm run wasm      # builds public/wasm/studio-mt and studio-st with Emscripten
npm run dev       # http://localhost:5173
```

`npm run build` writes the finished site to `apps/web/dist/`, and `npm run preview` serves it.
Add `?single` to the address to force the single-threaded build.

To publish your own copy, enable GitHub Pages with "GitHub Actions" as the source in the
repository settings; [pages.yml](.github/workflows/pages.yml) then deploys every push to `main`.

## Command line

`rt-cli` renders; `rt-cli analyze` analyses. Both take the same scene options: fractal terrain,
a real place or a city. `rt-cli --help` and `rt-cli analyze --help` list everything.

### Cities

```bash
./build/rt-cli --city manhattan --day 355 --hour 12 --out manhattan.png        # bundled, offline
./build/rt-cli --city vienna --animate 172 --frames 48 --width 640 --spp 16 --out vienna.gif
./build/rt-cli --center 51.5138,-0.0984 --extent 0.5 --buildings --out london.png  # anywhere
```

| Midtown Manhattan | Russian Hill, San Francisco |
| --- | --- |
| ![Midtown Manhattan at noon in midwinter](docs/manhattan.png) | ![Russian Hill on an equinox afternoon](docs/sf-russian-hill.png) |
| Noon on 21 December, with the Empire State Building: 416 buildings in a 500 m square. Even at midday the winter sun is only 26° up, and the tower's shadow is about 800 m long. | 4 pm on 21 March: 529 buildings on a hill that rises from 24 m to 98 m across the square, so the slope and the buildings shade each other. |

| Option | Default | Description |
| --- | --- | --- |
| `--city NAME` | | `vienna`, `manhattan` or `sf-russian-hill`, loaded from [data/cities/](data/cities/) |
| `--center LAT,LON` `--buildings` | | Any square on Earth, with its buildings fetched from Overpass. Keep `--extent` to 2 km or less |
| `--osm-cache DIR` | `osm-cache` | Where Overpass responses are kept; each area is fetched once |
| `--day N` | | Day of the year for the sun, 1–365 (172 is 21 June) |
| `--hour H` | `12` | Local solar time |
| `--animate DAY` | | Write an animated GIF of that day, sunrise to sunset; `--out` must end in `.gif` |
| `--frames N` | `36` | Frames in the animation |

`--day`, `--hour` and `--animate` work for terrain too. The bundled blocks were chosen for how
many of their buildings carry a measured height in OpenStreetMap (255 of 273 in Vienna); see
[data/cities/](data/cities/README.md).

### Solar estimate

```bash
./build/rt-cli analyze --city vienna --mode solar                       # roofs as they lie
./build/rt-cli analyze --city vienna --mode solar --panel-tilt 35       # 35° panels, facing south
./build/rt-cli analyze --city vienna --mode solar --show access --out access.png
./build/rt-cli analyze --center 51.5138,-0.0984 --extent 0.5 --buildings --mode solar --climate pvgis
```

The last one downloads that place's monthly sunshine from PVGIS. The first prints:

```
OSM:     273 buildings from data/cities/vienna.json (heights: 255 tagged, 6 from levels, 12 guessed)
Terrain: Innere Stadt, Vienna, 532471 triangles, built in 1.00 s
Grid:    256x256 cells placed on the surface in 0.01 s
Sun:     latitude 48.21, every 7 days at 15-minute steps: 2545 daytime sun positions
Surface: the ground and roofs as they lie
Horizon map:  49,955,472 rays in 6.36 s (128 directions), solar maps 0.30 s
Climate:      calibrated to 1281 kWh/m^2 a year on level ground, 45% diffuse (PVGIS-SARAH2, 2015-2020 mean)
Roofs:        219 of 233 buildings analysed; panels on their usable parts: 10287 kWp, 10219 MWh a year
              best roofs:  osm id         usable m^2  access  kWh/m^2   kWp   MWh/yr
               1.       212496461        4244     74%     1169  594.1   555.8  heritage-listed; pitched roof, modelled flat; height guessed
               2.         1362150        2211    100%     1278  309.6   316.5  cut off at the edge of the area
               3.         1541660        2288     87%     1139  320.3   291.9  heritage-listed; pitched roof, modelled flat
               4.         2253273        1603     96%     1235  224.4   221.7  heritage-listed; pitched roof, modelled flat
               5.         1541548        1476    100%     1278  206.6   211.2  heritage-listed; cut off at the edge of the area
```

The number one "roof" is St. Stephen's Cathedral, and the notes say why it shouldn't be quoted.

| Option | Default | Description |
| --- | --- | --- |
| `--mode solar` | | Yearly solar energy instead of sun-hours |
| `--show NAME` | `global` | The map drawn: `global`, `beam`, `diffuse`, `access`, `shading-loss` or `sky-view`. The CSV has all of them |
| `--panel-tilt D` | | Measure on panels tilted D degrees instead of on the surface itself |
| `--panel-azimuth D` | toward the equator | Compass direction the panels face |
| `--climate WHAT` | the city's own, else `clear` | `pvgis` to download the place's monthly records, `GHI,DHI` for yearly totals on level ground in kWh/m², or `clear` |
| `--report PATH` | `<name>-roofs.csv` | Per-roof estimate (with buildings) |
| `--usable-access F` | `0.8` | Solar access a roof cell needs to count as usable |
| `--coverage F` | `0.7` | Share of the usable roof the panels cover |
| `--efficiency F` | `0.2` | Panel efficiency: kWp per m² of panel |
| `--pr F` | `0.8` | Performance ratio: inverter, wiring, heat and soiling losses |
| `--directions N` | `64`, or `128` with buildings | Compass directions in the horizon map |

The roof CSV has one row per building: rank, OpenStreetMap type and id, position, height and
where it came from, roof shape, heritage and clipped flags, roof and usable area, solar access,
kWh/m² on the roof and on its usable part, kWp, kWh a year, and the notes. The cell CSV gains the
building's OpenStreetMap id and every solar quantity.

### Rendering

```bash
./build/rt-cli --out terrain.png
```

| Option | Default | Description |
| --- | --- | --- |
| `--scene NAME` | `terrain` | `terrain` for the fractal mountains, `showcase` for the sphere scene |
| `--width N` | `1200` | Image width in pixels (height follows the 16:9 aspect ratio) |
| `--spp N` | `500` | Samples per pixel |
| `--threads N` | `0` | Worker threads; `0` uses every hardware thread |
| `--seed N` | `1` | Random seed for the scene layout and the render |
| `--no-bvh` | off | Intersect objects with a linear scan instead of the BVH |
| `--no-sun` | off | Light with the sky alone: no sun and no shadow rays |
| `--quiet` | off | Don't print progress |
| `--out PATH` | `image.png` | Output file, `.png`, `.ppm` or (with `--animate`) `.gif` |

For a quick preview, use something like `--res 256 --width 500 --spp 32`.

### Terrain options

| Option | Default | Description |
| --- | --- | --- |
| `--res N` | `512` | Heightfield vertices per side; the triangle count grows with the square of this |
| `--octaves N` | `9` | Noise octaves; more octaves means finer detail at a linear cost |
| `--frequency F` | `1.6` | Mountains across the field at the coarsest octave |
| `--ridge F` | `0.78` | `0` is rounded fBm hills, `1` is pure ridged multifractal |
| `--warp F` | `0.35` | Domain warp strength; `0` turns warping off |
| `--height F` | `3.2` | World height of the tallest possible peak |
| `--sun-elev D` | `19` | Sun elevation above the horizon, in degrees |
| `--sun-azim D` | `250` | Sun azimuth, in compass degrees: `0` north, `90` east |
| `--no-plain` | off | Leave out the flat plain the terrain sits on |

`--seed` picks the mountain range: the same seed always generates the same terrain.

### Sun-hours and viewsheds

```bash
./build/rt-cli analyze --mode sun-hours --lat 46.5 --out sun.png
./build/rt-cli analyze --quantity irradiance --out energy.png    # direct-beam kWh/m² instead of hours
./build/rt-cli analyze --method compare --no-render              # brute force and horizon map side by side
./build/rt-cli analyze --mode viewshed --observer 0.3,0.7 --target 0.01 --out mast.png
```

Each analysis writes three files: the 3D render with the result painted on, a `-map.png` with
north up, and a `.csv` with one row per cell. It also prints the range and mean of the result.

| Option | Default | Description |
| --- | --- | --- |
| `--mode NAME` | `sun-hours` | `sun-hours`, `solar` or `viewshed` |
| `--out PATH` | `<mode>.png` | The render; the map and CSV are named after it |
| `--grid N` | `256` | Analysis cells per side |
| `--no-render` | off | Write only the map and the CSV |
| `--width N`, `--spp N` | `1200`, `64` | Render size and samples per pixel |
| `--lat D` | place, or `46.5` | Latitude in degrees north: a real place's own, or 46.5 (through the Swiss Alps) for generated terrain |
| `--day-step N` | `7` | Sample every Nth day of the year |
| `--minutes N` | `15` | Time step through each sampled day |
| `--quantity NAME` | `hours` | `hours` per year, or direct-beam `irradiance` in kWh/m² per year |
| `--method NAME` | `horizon` | `horizon`, `brute`, or `compare` to run both |
| `--observer U,V` | highest point | Viewshed observer, in 0–1 terrain coordinates (U west to east, V north to south) |
| `--eye F` | `0.002` | Observer height above the ground |
| `--target F` | `0` | Height above the ground that must be visible |

World units are kilometres: the default terrain is 10 km across with peaks up to 3.2 km, so
`--eye 0.002` is a person standing on the summit. Sun-hours count direct sun only and assume a
clear sky: they measure how much the surroundings shade each point, not the local weather.

![Annual sun-hours painted onto the terrain](docs/sun-hours.png)

| Sun-hours | Irradiance | Viewshed |
| --- | --- | --- |
| ![Sun-hours map](docs/sun-hours-map.png) | ![Irradiance map](docs/irradiance-map.png) | ![Viewshed map](docs/viewshed-map.png) |
| Hours of direct sun per year. The median cell gets about 3,000; the deepest north-facing hollows get under 1,000, and a few south faces get all 4,380 hours of daylight there are. | Direct-beam energy in kWh/m² per year, which also rewards slopes that face the sun squarely: the south faces light up. | Ground visible from the highest peak (red) in orange: 30% of the terrain. |

Maps are drawn with north at the top and lit from the north-west, the cartographic convention.

### Real places

```bash
./build/rt-cli --place matterhorn --out matterhorn.png                # bundled, works offline
./build/rt-cli --center 36.2465,-112.1134 --extent 12 --out rim.png   # any latitude,longitude
./build/rt-cli analyze --place grand-canyon --out canyon-sun.png      # sun-hours at 36.1° N
./build/rt-cli analyze --place matterhorn --mode viewshed --eye 0.01 --out summit.png
```

![The Matterhorn and the glaciers of the Swiss-Italian border, from real elevation data](docs/matterhorn.png)

*The Matterhorn, 16 km square, from 30 m elevation data. The snow line is set at 2,900 m.*

| Grand Canyon | Mount Fuji |
| --- | --- |
| ![The Grand Canyon](docs/grand-canyon.png) | ![Mount Fuji](docs/fuji.png) |
| 24 km square across the canyon: the South Rim, the Colorado River 1,400 m below it, and the higher North Rim. | 32 km square: the whole cone, its summit crater and the foothills. True scale, with no vertical exaggeration. |

| Sun-hours in the Grand Canyon | Viewshed from the Matterhorn |
| --- | --- |
| ![Sun-hours in the Grand Canyon](docs/grand-canyon-sun-hours.png) | ![Viewshed from the Matterhorn](docs/matterhorn-viewshed.png) |
| The plateaus get all 4,385 hours of daylight a year; north-facing walls and narrow side canyons get as few as 436. | Orange is the ground visible from the summit (red): 42% of the square. The summit's own steep faces stay hidden, as they do from any convex peak. |

| Option | Default | Description |
| --- | --- | --- |
| `--place NAME` | | `grand-canyon`, `matterhorn` or `fuji`, loaded from [data/places/](data/places/) |
| `--center LAT,LON` | | The centre of any square on Earth, in degrees north and east |
| `--extent KM` | `20` | Side of the square around `--center` |
| `--zoom N` | automatic | Tile zoom from 0 to 15; each step halves the pixel size and quadruples the download |
| `--exaggerate F` | `1` | Vertical exaggeration |
| `--download` | off | Fetch tiles for a `--place` instead of using its bundled copy (needed for `--res` above 512) |
| `--tile-cache DIR` | `tile-cache` | Where downloaded tiles are kept; each is downloaded once, ever |
| `--save-dem PATH` | | Also write the region's elevations as one Terrarium PNG. The bundled places were made this way |

Downloading needs `curl`, which comes with Windows 10 and later, macOS and Linux.

**What 30 m data can't show.** A sharp summit is narrower than a data pixel, so the data rounds
it into a dome: the Matterhorn's 4,478 m peak comes out at 4,354 m at every zoom level up to 14.
From 2 m above that dome you can't see down the faces, so only 13% of the square is visible.
Raising the eye to 10 m stands in for the missing pinnacle and brings it to 42%.

## What the estimate doesn't know

The per-roof numbers are a screening estimate: good for ranking roofs and for a first figure, not
a substitute for a site survey. What it leaves out:

- **Roof shape.** Every roof is modelled flat at the building's height. Roofs tagged as pitched in
  OpenStreetMap are flagged, because their yield depends on which way the slopes face.
- **Trees, chimneys, plant rooms and parapets.** None of them are in OpenStreetMap's footprints.
- **Missing heights.** Where OSM has no height or level count, a default for the building type is
  used, and the roof is flagged. Coverage varies a lot between cities.
- **Panel layout.** Panels are assumed to cover 70% of the usable area, not packed around
  obstacles and setbacks.
- **The sky's shape.** Diffuse light is treated as coming evenly from the whole sky. Real skies
  are brighter near the sun, which favours tilted panels: this is the 2.7% gap to PVGIS.
- **The weather's timing.** Measured sunshine is applied per month, so the clouds are spread
  evenly over each month's hours.
- **Live areas in the browser** use a clear sky, because PVGIS can't be called from a web page.
  The page says so. The bundled cities and the CLI use measured climate.
- **Beyond the square.** Hills and towers outside the loaded area cast no shade.

## Performance

All timings are on an Intel i7-10870H (8 cores, 16 threads).

### Solar estimate against PVGIS

Vienna, open flat roofs and an unshaded 35° south-facing panel, against
[PVGIS 5.2](https://re.jrc.ec.europa.eu/pvg_tools/) for the same place (SARAH2 records,
2015–2020):

| Surface | Clear sky | Measured climate | PVGIS | Difference |
| --- | --- | --- | --- | --- |
| Level ground, kWh/m² a year | 1,717 | 1,281 | 1,281 | 0% (calibrated to it) |
| 35° panel facing south | 2,162 | 1,436 | 1,476 | −2.7% |

A clear sky every day overstates Vienna's sunshine by a third, and has only 15% of its light diffuse
where Vienna measures 45%. Scaling the beam and diffuse light separately, month by month, fixes
the level-ground total by construction. The tilted panel is an independent check: it depends on
the split between beam and diffuse, the seasons and the sky model, and lands within 3%.
[ADR 6](docs/adr/0006-measured-climate.md) has the reasoning.

### Horizon maps in a city

A building's edge is a sharp step in the skyline, so the number of compass directions matters
more in a city than on terrain. Sun-hours on 256×256 cells, the default year sampling (2,545 sun
positions), horizon map against brute force:

| City | Directions | Horizon map | Speedup | Mean difference | Worst cell | Cells within 1% |
| --- | --- | --- | --- | --- | --- | --- |
| Vienna | 64 | 27.9 M rays, 3.6 s | 3.8× | 0.47% | 4.2% | 88.5% |
| | **128** | 50.0 M rays, 6.7 s | 2.1× | 0.23% | 2.1% | 98.7% |
| | 256 | 92.3 M rays, 11.8 s | 1.2× | 0.13% | 1.3% | 100% |
| Manhattan | 64 | 31.4 M rays, 4.9 s | 3.8× | 0.70% | 4.8% | 74.8% |
| | **128** | 54.8 M rays, 8.5 s | 2.2× | 0.37% | 2.4% | 95.4% |
| | 256 | 98.6 M rays, 15.2 s | 1.2× | 0.20% | 1.6% | 99.9% |
| Russian Hill | 64 | 27.9 M rays, 3.8 s | 3.6× | 0.39% | 3.9% | 92.5% |
| | **128** | 49.0 M rays, 6.5 s | 2.1× | 0.21% | 2.0% | 99.5% |
| | 256 | 89.7 M rays, 11.8 s | 1.2× | 0.12% | 1.1% | 100% |

Brute force casts about 167 million rays each time: 14 s in Vienna and Russian Hill and 19 s
among Manhattan's towers. Differences are relative to the maximum, about 4,380 hours.

Each doubling of the directions roughly halves the error and doubles the cost of the skyline.
128, the default for cities, keeps every cell within 2.4% and nearly all within 1%, while still
running twice as fast as brute force. As on terrain, the gap widens with finer sampling of the
year, because only brute force pays for every extra sun position. Manhattan is the hardest case:
its narrow streets between tall towers make the sharpest skylines.

### Terrain

Terrain scene at 400×225 and 32 samples per pixel. The heightfield's resolution sets the triangle
count: a 512×512 grid is 522,242 triangles. "Build" covers generating the terrain, meshing it and
building the BVH; each figure is the middle of three runs.

| Grid | Triangles | Build | Render |
| --- | --- | --- | --- |
| 128×128 | 32,258 | 0.05 s | 0.80 s |
| 256×256 | 130,050 | 0.20 s | 0.97 s |
| 512×512 | 522,242 | 0.92 s | 1.09 s |

Sixteen times the geometry costs about 1.4× the render time, which is the BVH doing its job: the
cost of a ray grows with the *depth* of the tree, not the number of triangles in it. The build is
what actually scales with the triangle count, and at 512×512 three quarters of it is the BVH
itself.

A deliberately small mesh (7,938 triangles at 200×112 and 8 samples per pixel) with and without
the BVH:

| Configuration | Time | Speedup |
| --- | --- | --- |
| BVH | 0.06 s | 106× |
| Linear scan over every triangle | 6.37 s | 1× |

Direct sun lighting costs about 22% on top of a sky-lit render (1.12 s against 0.91 s at
512×512), and buys crisp shadows with soft penumbrae that path tracing alone would essentially
never find: the sun covers about 0.001% of the sky.

### Sun-hours: brute force against horizon maps

Annual sun-hours for a 256×256 grid over the 512×512 fractal terrain at latitude 46.5°, computed
both ways with `rt-cli analyze --method compare`, for increasingly fine samplings of the year:

| Year sampled | Sun positions | Brute force | Horizon map | Speedup | Worst cell difference |
| --- | --- | --- | --- | --- | --- |
| Every 30 days, 30-minute steps | 304 | 1.9 s | 5.6 s | 0.3× | 2.0% |
| Every 7 days, 15-minute steps (default) | 2,545 | 15.5 s | 5.9 s | 2.6× | 1.3% |
| Every day, 15-minute steps | 17,610 | 112 s | 7.0 s | 16× | 1.0% |
| Every day, 5-minute steps | 52,826 | 333 s | 8.4 s | 40× | 0.9% |

Brute force casts one shadow ray per cell per sun position: 3.5 billion rays for the last row.
The horizon map instead measures each cell's skyline in 64 compass directions (24 million rays,
the same in every row), after which a sun position costs a table lookup. The crossover sits
around a thousand sun positions; below it, brute force is simply cheaper.

Two details make the skyline search cheap. Because terrain is a heightfield, a blocked ray means
every lower ray in that direction is blocked too, so the skyline can be found by bisection on
elevation. And neighbouring directions have nearly the same skyline, so each search starts from
the previous direction's answer. [ADR 3](docs/adr/0003-horizon-maps.md) has more.

On real terrain the two agree even more closely: on the Matterhorn the worst cell differs by
0.7%, and the horizon map is 2.6× faster.

### Native against WebAssembly

The same horizon map built natively and in Chrome: fractal terrain at 256×256 (130,050
triangles), 160×160 analysis cells, 64 directions. Both cast exactly the same 9,310,408 rays,
which also shows the two builds compute the same thing. Browser figures are the middle of three
runs.

| Build | 16 threads | 1 thread |
| --- | --- | --- |
| Native (g++ -O3) | 2.46 s | 15.89 s |
| WebAssembly (Emscripten -O3, SIMD) | 4.63 s | 30.50 s |

WebAssembly runs at about half native speed, and threads help both equally: 6.5× on 8 cores with
hyper-threading.

In a city, the browser builds Vienna's horizon map (160×160 cells, 128 directions, 19.5 million
rays) in 4.3 s on 16 threads. After that, changing the panel tilt redraws the energy map in about
0.17 s, because it is only lookups.

### Spheres

![The sphere showcase scene](image.png)

Showcase scene (about 480 spheres) at 400×225 and 32 samples per pixel:

| Configuration | Time | Speedup |
| --- | --- | --- |
| Original single-file version, `g++ -O2` | 25.1 s | 1× |
| Original single-file version, `g++ -O3` | 15.7 s | 1.6× |
| Linear object scan, 1 thread | 15.7 s | 1.6× |
| BVH, 1 thread | 3.54 s | 7.1× |
| BVH, 2 threads | 2.10 s | 12× |
| BVH, 4 threads | 1.16 s | 22× |
| BVH, 8 threads | 0.77 s | 33× |
| BVH, 16 threads | 0.62 s | 40× |

Thread scaling flattens past 8 threads because the CPU has 8 physical cores; the extra 8 are
hyper-threads sharing them. Each thread has its own random generator, and hit records hold a
plain material pointer instead of a `shared_ptr`, whose atomic reference count every thread would
otherwise hit on every intersection.

## Architecture

```mermaid
flowchart LR
    subgraph engine["engine/ · header-only C++17, no I/O"]
        scene["scenes<br/>terrain, places, cities"] --> bvh["BVH"]
        bvh --> render["renderer"]
        bvh --> analysis["horizon maps<br/>sun-hours, solar, roofs"]
    end
    cli["rt-cli<br/>files, curl, PNG/GIF/CSV"]
    web["browser app<br/>WebAssembly in a Web Worker"]
    engine --> cli
    engine --> web
    tests["doctest"] --> engine
```

The engine never opens a file or a socket, so the same headers build the native CLI, the
WebAssembly module and the tests. [docs/architecture.md](docs/architecture.md) has the full module
diagram and the path from an Overpass response to a roof estimate.

The main design decisions, and what they cost, are recorded as short decision records:

1. [The engine does no I/O](docs/adr/0001-engine-without-io.md)
2. [A general BVH, not a heightfield-specific traversal](docs/adr/0002-general-bvh.md)
3. [Horizon maps for sun over a year](docs/adr/0003-horizon-maps.md)
4. [Horizon maps still hold for 2.5D cities](docs/adr/0004-horizon-maps-for-cities.md)
5. [Everything runs in the visitor's browser](docs/adr/0005-no-server.md)
6. [Calibrate the clear sky to measured climate](docs/adr/0006-measured-climate.md)
7. [Our own JSON reader](docs/adr/0007-own-json-reader.md)

## Building and testing

### Tech stack

- **Engine and command line:** C++17, built with CMake
- **Browser app:** the same C++ compiled to WebAssembly with Emscripten, and a TypeScript front end built with Vite
- **Dependencies:** the C++ standard library, plus four vendored single-header libraries in [third_party/](third_party/): [stb_image](https://github.com/nothings/stb) and stb_image_write for PNGs, [gif.h](https://github.com/charlietangora/gif-h) for animated GIFs, and [doctest](https://github.com/doctest/doctest) for unit tests. The front end's only packages are Vite and TypeScript

### Prerequisites

- A C++17 compiler such as `g++`, `clang++` or MSVC
- CMake 3.20 or newer (Ninja recommended)
- `curl` on the `PATH` for downloading tiles, buildings and climate records (bundled data works without it)
- For the browser app only: the Emscripten SDK 4.0.10 and Node.js

On Windows, MSYS2 provides the compiler, CMake and Ninja: install `mingw-w64-x86_64-gcc`,
`mingw-w64-x86_64-cmake` and `mingw-w64-x86_64-ninja` with `pacman`, then put
`C:\msys64\mingw64\bin` on your `PATH` before building.

### Build

```bash
git clone https://github.com/Psybernetic7/ray-tracer.git
cd ray-tracer
cmake -S . -B build -G Ninja
cmake --build build
```

### Run the tests

```bash
ctest --test-dir build --output-on-failure
```

The 81 test cases check, among other things, that:

- the BVH finds exactly the hits a brute-force scan finds, and renders are identical on any
  number of threads
- rays can't slip between two triangles that share an edge
- the sun's position matches known values: London's 62° midsummer noon sun, Sydney's winter sun
  in the northern sky, and polar night
- horizon-map sun-hours agree with brute force on fractal terrain, and the solar beam beside a
  building matches one shadow ray per sun position
- polygons with holes triangulate to exactly their area, and broken outlines still terminate
- a building's shadow reaches as far as trigonometry says
- OSM heights in metres, feet and levels parse correctly, and building parts inherit their
  building's roof and heritage tags
- the closed-form sky view factor matches a Monte Carlo estimate, and is ½ at the foot of a long
  wall
- panels tilted toward the equator collect more over a year than flat ones, and ground
  reflection adds exactly what the tilt formula says
- calibrating to Vienna's PVGIS records gives back exactly its 1,281 kWh/m² global and 579 diffuse
- Terrarium decoding matches Everest's height to the encoding's 1/256 m, and stitched tiles have
  no seams
- the browser app's session object renders progressively, picks the building under the cursor,
  and reuses its horizon map when only the latitude or the panels change

Five more tests render, animate and analyse a bundled place and the bundled cities end to end,
offline. CI runs everything on Ubuntu and Windows for every push, and builds the browser app as
well.

## Project structure

```
.
├── engine/                 # Header-only core (no file, console or network I/O)
│   ├── rtheader.h          # Common includes and usings
│   ├── parallel.h          # parallel_for over a pool of threads
│   ├── math/               # vec3, ray, interval, color, colormaps, constants, random generator
│   ├── geometry/           # Hittable interface, sphere, triangle, heightfield, polygons, AABB, BVH
│   ├── terrain/            # Noise, fBm, ridged multifractal, DEM tiles, place presets
│   ├── city/               # JSON reader, Overpass parsing, building extrusion, city presets
│   ├── lighting/           # Directional sun, solar position, clear-sky irradiance, climate
│   ├── analysis/           # Analysis grid, horizon maps, sun-hours, solar yield, roof report, viewsheds
│   ├── render/             # Camera, materials, framebuffer, multithreaded renderer
│   └── scenes.h            # Scene setup shared by the command line and the browser app
├── apps/cli/               # Command line: render and analyze, downloads, image, GIF and CSV output
├── apps/web/               # Browser app
│   ├── native/             # Session class and JavaScript bindings, compiled to WebAssembly
│   ├── src/                # Page, engine worker and their message protocol (TypeScript)
│   └── public/             # Service worker for cross-origin isolation
├── data/places/            # Bundled elevation for the preset places (Terrarium PNGs)
├── data/cities/            # Bundled city blocks: OpenStreetMap buildings and elevation
├── docs/                   # Architecture, decision records, reference renders and screenshots
├── tests/                  # Unit tests (doctest)
├── third_party/            # Vendored single-header libraries
├── .github/workflows/      # CI (native build and tests) and the web app build and deploy
└── CMakeLists.txt          # Native build, or the WebAssembly module under Emscripten
```

## Roadmap

The project was built in milestones, each ending in something visible.

| Milestone | Status | What it adds |
| --- | --- | --- |
| M0 Foundation | Done | Engine library, BVH, multithreaded tile renderer, PNG output, CMake, tests, CI |
| M1 Fractal terrain | Done | Noise terrain, triangle meshes, directional sun and shadows, slope and height shading |
| M2 Sun and visibility analysis | Done | Solar position, sun-hours, irradiance, horizon maps, viewsheds, maps and CSV |
| M3 Real places | Done | Real elevation data from public terrain tiles for any place, with bundled Grand Canyon, Matterhorn and Mount Fuji |
| M4 Browser app | Done | WebAssembly build in a Web Worker: orbit, drag the sun, generate worlds, load any place, click a point to see its viewshed |
| M5 Cities | Done | OpenStreetMap buildings on real terrain, the sun by date and time, shadow animations |
| M6 Solar estimate | Done | Diffuse and reflected light, panel tilt, solar access, measured climate, per-roof report |
| M7 Showcase polish | Done | Architecture diagrams, decision records, city benchmarks, this README |

Ideas for later: pitched roofs from `roof:shape` and `roof:direction`; a LiDAR surface model for
one city, which would bring in trees and true roof shapes; a distant horizon from a coarse
elevation ring around the city; and packing panels onto each roof.

## Data credits

**Buildings** © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright), available
under the [Open Database License](https://opendatacommons.org/licenses/odbl/). The bundled city
files in [data/cities/](data/cities/) are extracts and remain under the ODbL. The CLI prints the
credit and the browser app shows it.

**Climate** for the solar estimate is from
[PVGIS](https://re.jrc.ec.europa.eu/pvg_tools/) © European Union, 2001–2026.

**Elevation** comes from the [Terrain Tiles](https://registry.opendata.aws/terrain-tiles/)
dataset on AWS Open Data (Mapzen, a Linux Foundation project). The bundled files in
[data/places/](data/places/) and [data/cities/](data/cities/) are resampled from it. Its
[attribution terms](https://github.com/tilezen/joerd/blob/master/docs/attribution.md) ask for the
following credits:

* ArcticDEM terrain data DEM(s) were created from DigitalGlobe, Inc., imagery and funded under National Science Foundation awards 1043681, 1559691, and 1542736;
* Australia terrain data © Commonwealth of Australia (Geoscience Australia) 2017;
* Austria terrain data © offene Daten Österreichs – Digitales Geländemodell (DGM) Österreich;
* Canada terrain data contains information licensed under the Open Government Licence – Canada;
* Europe terrain data produced using Copernicus data and information funded by the European Union - EU-DEM layers;
* Global ETOPO1 terrain data U.S. National Oceanic and Atmospheric Administration
* Mexico terrain data source: INEGI, Continental relief, 2016;
* New Zealand terrain data Copyright 2011 Crown copyright (c) Land Information New Zealand and the New Zealand Government (All rights reserved);
* Norway terrain data © Kartverket;
* United Kingdom terrain data © Environment Agency copyright and/or database right 2015. All rights reserved;
* United States 3DEP (formerly NED) and global GMTED2010 and SRTM terrain data courtesy of the U.S. Geological Survey.
