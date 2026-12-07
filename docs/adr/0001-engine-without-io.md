# 1. The engine does no I/O

**Status:** accepted (M0), held through every milestone since

## Context

The project was always meant to have two front ends: a native command line for development,
benchmarks and batch runs, and a browser app for anyone to click on. The two live in very
different worlds. The command line has a file system, `curl` and a terminal. The browser has
`fetch`, a Web Worker and no file system at all, and what it may download is limited by CORS.

## Decision

Everything under `engine/` is header-only C++17 that takes bytes and numbers in and gives pixels
and numbers back. It never opens a file, prints, or touches the network. A terrain tile arrives as
an already-decoded grid of heights, a city as the text of an Overpass response, a climate as
24 numbers. Reading, downloading, caching and encoding all live in `apps/cli/` or `apps/web/`.

## Consequences

- The same headers compile unchanged with g++, MSVC and Emscripten. Nothing is `#ifdef`'d for
  the browser inside the engine.
- Tests drive everything directly, including the browser app's session class
  ([studio.h](../../apps/web/native/studio.h)), with no browser and no network. CI runs the same
  tests on Ubuntu and Windows.
- Each front end has to do its own fetching, so it does it the way its platform allows. The CLI
  retries Overpass with backoff and caches every response on disk. The browser fetches tiles and
  buildings from the worker.
- Where a platform can't fetch something, the feature degrades only on that platform. PVGIS
  sends no CORS headers, so measured-climate calibration for any location is CLI-only. The
  browser uses the climate bundled with each city and labels live regions as clear sky.
- Elevation PNGs are decoded with stb_image in the WebAssembly bindings rather than by the
  browser, whose colour management could change the colours that encode the heights. That is
  front-end code, but it is shared C++, so both apps decode identically.
