# 5. Everything runs in the visitor's browser

**Status:** accepted (M4)

## Context

The browser demo needs to render a half-million-triangle terrain or a city, and run analyses
that cast tens of millions of rays. That could be done on a server that streams images, or on
the visitor's own machine.

## Decision

No server. The engine is compiled to WebAssembly and runs in a Web Worker on the visitor's
CPU, on every core where the browser allows threads. The site is static files on GitHub Pages,
built and deployed by GitHub Actions.

## Consequences

- Hosting is free and needs no upkeep. The demo can't run out of server capacity, and there is
  nothing to keep patched or paying for.
- Speed depends on the visitor. WebAssembly runs at about half native speed (4.63 s against
  2.46 s for the same 9.3 million rays on 16 threads). The UI hides it by showing a quarter-size
  preview at once and refining progressively, and any change interrupts the work within one pass.
- Threads need `SharedArrayBuffer`, which needs a cross-origin isolated page. GitHub Pages can't
  send the headers, so a service worker adds them. A single-threaded build is the fallback.
- Live data must be fetchable from a browser. AWS Terrain Tiles and the Overpass API send CORS
  headers, so any place and any city block load live. PVGIS doesn't, so live regions use a clear
  sky, labelled as such. The bundled cities carry their measured climate with them.
- The download stays small, under 300 KB per WebAssembly module, partly because the engine
  avoids large dependencies (see [ADR 7](0007-own-json-reader.md)).
