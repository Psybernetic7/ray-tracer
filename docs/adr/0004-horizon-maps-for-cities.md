# 4. Horizon maps still hold for 2.5D cities

**Status:** accepted (M5, direction count revised in M6)

## Context

Horizon maps ([ADR 3](0003-horizon-maps.md)) depend on the scene being a heightfield. Along any
compass direction, a blocked ray must mean every lower ray is blocked too. That is what lets the
skyline be found by bisection, and what lets one elevation angle per direction stand for
everything the sky hides.

Real buildings break that in places. OpenStreetMap describes walkways, arcades, cantilevered
upper floors and bridges as building parts with a `min_height`: solid above, open below. A ray
can pass under one of them, while a higher ray in the same direction is blocked.

Adding cities without horizon maps would have meant brute force for every sun position: 167
million rays for a 256×256 grid at the default sampling, against 50 million.

## Decision

Keep the city a 2.5D surface. Every building, and every building part, is extruded from its roof
all the way down into the ground, ignoring `min_height`. Each block is seated on the lowest
terrain under its footprint, so it reaches the ground even on a slope. With nothing overhanging,
the monotonicity argument holds exactly, and the horizon map is built and used with no code
changes at all.

Raise the number of compass directions for scenes with buildings from 64 to 128, measured against
brute force (below).

## Consequences

- Cities reuse the whole analysis pipeline, including the browser's "only lookups" updates when
  the latitude, the panels or the climate change.
- The space under an overhang is treated as solid. Ground right under an arcade or a bridge is
  shown as building, and the street beside it is a little more shaded than it really is. In
  practice this is rare. Most raised parts are the upper stages of a building standing on its own
  lower part, where filling down changes nothing. Of the 42 raised parts in the bundled Manhattan
  block, 40 stand on something at least as tall; Vienna's only one does too.
- A building's edge is a step in the skyline, much sharper than a ridge, and the horizon is
  interpolated between sampled directions. With 64 directions, narrow gaps between buildings are
  smeared. Sun-hours against brute force on the bundled cities, 256×256 cells:

  | Worst cell (mean) | 64 directions | 128 | 256 |
  | --- | --- | --- | --- |
  | Vienna | 4.2% (0.47%) | 2.1% (0.23%) | 1.3% (0.13%) |
  | Manhattan | 4.8% (0.70%) | 2.4% (0.37%) | 1.6% (0.20%) |
  | Russian Hill | 3.9% (0.39%) | 2.0% (0.21%) | 1.1% (0.12%) |
  | Speedup over brute force | 3.6–3.8× | 2.1–2.2× | 1.2× |

  128 directions halves the error for about 1.8× the rays, and the horizon map is still twice as
  fast as brute force at the default sampling. 256 halves it again, but is then barely faster
  than brute force. Cities default to 128; terrain keeps 64, where it is already within 1.3%.
- The map's memory doubles with the directions: 128 floats per cell, 32 MB for 256×256 cells.
- Anything that genuinely isn't 2.5D (trees with a canopy, a LiDAR point cloud) would need brute
  force or a different method. That is the price of the optimisation.
