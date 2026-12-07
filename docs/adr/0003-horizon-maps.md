# 3. Horizon maps for sun over a year

**Status:** accepted (M2)

## Context

Annual sun-hours ask, for every cell of a grid, whether the sun is visible at every sampled
moment of a year. The direct way, brute force, casts one shadow ray per cell per sun position.
With 65,536 cells and 2,545 sun positions (every 7th day, every 15 minutes) that is 167 million
rays. Daily sampling every 5 minutes is 3.5 billion, and the cost grows with every refinement.

## Decision

Measure each cell's skyline once: the elevation angle of the horizon in a fixed set of compass
directions (64 for terrain). After that, a sun position is a table lookup. Is the sun higher than
the skyline beneath its azimuth, interpolated between the two nearest directions?

Two properties keep the skyline search cheap:

- **Monotonicity.** On a heightfield, if a ray at some elevation is blocked, every lower ray in
  that direction is blocked too. So the skyline can be found by bisection on elevation.
- **Coherence.** Neighbouring directions have nearly the same skyline, so each search starts
  from the previous direction's answer and only has to pin down a degree or two. From a ridge,
  most directions have no skyline at all and cost a single ray.

Brute force stays in the code as the reference. `--method compare` runs both and reports their
agreement.

## Consequences

- The ray count no longer depends on how finely the year is sampled. Against brute force on the
  fractal range: 2.6× faster at the default sampling, 40× at every day in 5-minute steps, and
  within 1.3% at the worst cell, 0.1% on average.
- Below about a thousand sun positions brute force is cheaper, because the skyline costs a
  fixed 24 million rays. The default sampling is above that crossover.
- The skyline is sampled, so a sharp silhouette that falls between two directions is smeared.
  That is where the worst cells are. Cities need more directions (see
  [ADR 4](0004-horizon-maps-for-cities.md)).
- The map is reused for everything that only needs the sky: a new latitude, a different
  quantity (hours or energy), the diffuse sky's view factor, a new panel tilt or climate. The
  browser recomputes all of these without casting a ray.
- It only works while the scene is a heightfield. That constraint shaped how buildings were
  added (ADR 4).
