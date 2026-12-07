# Architecture

One C++ engine, two front ends. The engine is a set of headers that does no file, console or
network I/O: it takes bytes and numbers in and gives images and numbers back. The command line
wraps it with files, `curl` and image encoders. The browser app compiles the same headers to
WebAssembly and wraps them in a Web Worker and a page. Anything that touches the outside world
lives in a front end, so the engine can be unit-tested directly and built for any target.

```mermaid
flowchart TB
    subgraph engine["engine/ (header-only C++17, no I/O)"]
        direction TB
        math["math/<br/>vectors, rays, colour maps, RNG"]
        geometry["geometry/<br/>triangles, heightfields, polygons, BVH"]
        terrain["terrain/<br/>noise, Terrarium decoding, places"]
        city["city/<br/>JSON reader, OSM parsing, extrusion, cities"]
        lighting["lighting/<br/>sun position, clear sky, climate"]
        render["render/<br/>camera, materials, tile renderer"]
        analysis["analysis/<br/>grid, horizon maps, sun-hours,<br/>solar yield, roof report, viewshed"]
        scenes["scenes.h<br/>build a terrain or city model"]
        math --> geometry --> terrain & city
        math --> lighting
        geometry --> render & analysis
        lighting --> analysis
        terrain & city & render --> scenes
    end

    subgraph cli["apps/cli/ (native)"]
        clirun["rt-cli: render, analyze"]
        cliio["curl downloads with caches,<br/>PNG, GIF and CSV output"]
    end

    subgraph web["apps/web/ (WebAssembly + TypeScript)"]
        studio["studio.h<br/>session: keeps mesh, BVH,<br/>horizon map between calls"]
        bindings["bindings.cc<br/>embind, PNG decoding"]
        worker["worker.ts<br/>Web Worker: render loop, fetches"]
        page["main.ts<br/>controls, camera, roof card"]
        studio --> bindings --> worker <-->|"protocol.ts messages"| page
    end

    tests["tests/<br/>doctest"]

    scenes & analysis --> clirun
    clirun --- cliio
    scenes & analysis --> studio
    scenes & analysis & studio --> tests

    tiles[("AWS Terrain Tiles")] -.-> cliio & worker
    osm[("Overpass API<br/>OpenStreetMap")] -.-> cliio & worker
    pvgis[("PVGIS<br/>(CLI only: no CORS)")] -.-> cliio
```

Dashed lines are network fetches. Each front end does its own; the engine only ever sees the
response bytes.

## From a city block to a roof estimate

What `rt-cli analyze --city vienna --mode solar` does, and what the browser does when Energy is
chosen for a city:

```mermaid
flowchart LR
    json["Overpass JSON"] --> parse["parse_overpass_buildings<br/>heights from tags, levels<br/>or building type"]
    png["Terrarium PNG"] --> dem["decode_terrarium<br/>sample_region"] --> hf["heightfield_from_dem<br/>smoothed for cities"]
    parse --> extrude["extrude_buildings<br/>clip to the square, triangulate<br/>roofs, seat on the ground"]
    hf & extrude --> bvh["one BVH<br/>roof triangles carry<br/>a building id"]
    bvh --> grid["analysis_grid<br/>one ray down per cell:<br/>height, normal, building"]
    grid --> horizon["horizon_map<br/>skyline in 128 directions,<br/>by bisection"]
    sun["sun_samples<br/>NOAA position, Meinel beam,<br/>Liu–Jordan diffuse"] --> climate["scale_to_climate<br/>monthly PVGIS sunshine"]
    horizon & climate --> solar["solar_from_horizons<br/>beam + diffuse + reflected,<br/>shaded and unshaded"]
    solar --> report["roof_report<br/>usable area, kWp, kWh/yr, notes"]
    solar --> out1["map, render, CSV"]
    report --> out2["roofs CSV, roof card,<br/>Best roofs list"]
```

The expensive step is the horizon map: tens of millions of rays, once per scene. After that, the
year's 2,500 sun positions, the diffuse sky, a different panel tilt or a different climate are
table lookups and arithmetic. That is why the browser redoes the energy map in about 0.17 s,
without casting a single new ray, when the panel tilt changes, and why the same pass gives the unshaded value that
solar access is measured against.

## Engine modules

| Folder | What is in it |
| --- | --- |
| [math/](../engine/math/) | `vec3`, `ray`, `interval`, colour, viridis and inferno colour maps, a per-thread RNG |
| [geometry/](../engine/geometry/) | The `hittable` interface, spheres, triangles (Möller–Trumbore), heightfield meshing, polygon clipping and ear-clipping triangulation with holes, AABBs and the BVH |
| [terrain/](../engine/terrain/) | Gradient noise, fBm and ridged multifractal, Terrarium tile maths and decoding, bundled places |
| [city/](../engine/city/) | A small JSON reader, the Overpass query and parser (Simple 3D Buildings height rules), footprint extrusion, bundled cities with their climate |
| [lighting/](../engine/lighting/) | Sun position (NOAA), clear-sky beam and diffuse irradiance, the sun as a light, measured climate |
| [render/](../engine/render/) | Camera, materials (including analysis overlays), framebuffer, the multithreaded tile renderer |
| [analysis/](../engine/analysis/) | The analysis grid, horizon maps, sun-hours (horizon and brute force), solar yield, roof report, viewshed, overlay colours |
| [scenes.h](../engine/scenes.h) | Builds the sphere scene, fractal terrain, real terrain or a city, framed with a camera |
| [parallel.h](../engine/parallel.h) | `parallel_for` over a pool of threads; the only concurrency primitive |

## Threads

Two things run in parallel, both through `parallel_for`: the renderer, over 32×32 tiles pulled
from a shared counter, and the analysis, over rows of cells. Neither shares mutable state
between threads: each tile or row writes only its own output, and each thread has its own RNG,
reseeded per tile so a render is identical on any number of threads. In the browser the same code
runs on WebAssembly threads (pthreads over `SharedArrayBuffer`), or on one thread where the page
can't be cross-origin isolated.

## Design decisions

The reasoning behind the main choices is recorded in [docs/adr/](adr/):

1. [The engine does no I/O](adr/0001-engine-without-io.md)
2. [A general BVH, not a heightfield-specific traversal](adr/0002-general-bvh.md)
3. [Horizon maps for sun over a year](adr/0003-horizon-maps.md)
4. [Horizon maps still hold for 2.5D cities](adr/0004-horizon-maps-for-cities.md)
5. [Everything runs in the visitor's browser](adr/0005-no-server.md)
6. [Calibrate the clear sky to measured climate](adr/0006-measured-climate.md)
7. [Our own JSON reader](adr/0007-own-json-reader.md)
