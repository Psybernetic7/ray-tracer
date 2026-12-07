# 7. Our own JSON reader

**Status:** accepted (M5)

## Context

Buildings come from the Overpass API as JSON: an array of ways and relations, each with tags and
a list of coordinates. The engine has to parse it, because the browser hands the response text
straight to the WebAssembly module. The usual choice in C++ is nlohmann/json.

## Decision

A small recursive-descent reader in [json.h](../../engine/city/json.h), about 200 lines. It
supports objects, arrays, strings with escapes (including `\u` and surrogate pairs), numbers,
booleans and null. It reports failure instead of throwing.

## Consequences

- The WebAssembly module stays small. nlohmann/json is a 25,000-line header that would add an
  estimated 100–200 KB of code. The whole engine compiles to under 300 KB.
- It is tested on its own, on edge cases including escapes, nesting and malformed input. The
  end-to-end smoke tests in CI parse the bundled cities' real Overpass responses.
- It is not a general-purpose library. It is not streaming and does no schema mapping. Each
  value is a tree node, which is fine for a city block's response: a few hundred kilobytes for a
  bundled 400–500 m square.
- The same reader parses PVGIS's monthly JSON in the CLI.
