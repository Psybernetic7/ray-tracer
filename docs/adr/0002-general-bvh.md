# 2. A general BVH, not a heightfield-specific traversal

**Status:** accepted (M1)

## Context

Terrain is a heightfield: one height per grid point. Specialised structures exploit that. A 2D
grid walk (DDA) over the cells, or a quadtree of maximum heights, can trace a heightfield
without storing triangles at all. They are smaller in memory and often faster on pure terrain.

The renderer already had a bounding volume hierarchy over arbitrary `hittable`s from M0.

## Decision

Mesh the heightfield into ordinary triangles, two per cell, and put them in the existing BVH.
No terrain-specific traversal.

## Consequences

- One traversal for everything. The flat plain, the earth-coloured sides of a relief block and,
  later, every building of a city go into the same tree with no new intersection code. M5 added
  cities without touching the BVH at all.
- It scales the way a BVH should. Sixteen times the triangles (32,258 → 522,242) costs about
  1.4× the render time, because a ray's cost follows the tree's depth.
- The build is what grows with the mesh: 0.92 s at 512×512, three quarters of it in the BVH.
  It is paid once per terrain, and in the browser the session keeps the tree while the camera,
  sun or analysis changes.
- Memory is higher than an implicit grid would need: every triangle is stored. At 512×512 that
  is about half a million triangles, which fits comfortably even in WebAssembly's memory.
- Shadow and horizon queries use `occluded()`, an any-hit query that stops at the first
  blocker. It is the same tree, with less work per ray.
