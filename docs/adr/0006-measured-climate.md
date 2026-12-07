# 6. Calibrate the clear sky to measured climate

**Status:** accepted (M6)

## Context

The solar estimate was first built on a clear-sky model: Meinel's beam irradiance and the
Liu–Jordan diffuse share, every day of the year. That is the right tool for comparing roofs with
each other, but the absolute numbers were far off. Vienna's open flat roofs came out at
1,717 kWh/m² a year. PVGIS, the EU's reference tool built on satellite records, says 1,281.
Clouds take a quarter of the light away, and a clear sky has only 15% of its light diffuse,
where Vienna measures 45%. On a 35° panel the gap is wider: 2,162 against PVGIS's 1,476.

A solar installer quotes kWh, so overestimating by a third or more would make the per-roof
report misleading, not just imprecise.

## Options

1. **Keep the clear sky and document it.** Simplest, but the headline number is wrong.
2. **One clearness factor.** A single scalar for the whole year. This fixes the total but not
   the seasons: Vienna's winters are much cloudier than its summers. It also can't shift light
   from beam to diffuse, which matters for shaded and tilted surfaces.
3. **Hourly weather (a typical meteorological year).** The most accurate, but 8,760 rows per
   place, a heavier download and parser, and the sun samples would have to follow the weather
   file's hours.
4. **Monthly measured totals, beam and diffuse scaled separately.** 24 numbers per place.

## Decision

Option 4. For each month, compare the clear sky's beam and diffuse on open level ground with
PVGIS's measured global and diffuse irradiation. Scale every sun sample in that month by those
two ratios. Shade is still applied sample by sample: the climate decides how much light there
is, the geometry decides who gets it.

The bundled cities carry their PVGIS monthly values in
[cities.h](../../engine/city/cities.h). The CLI can fetch them for any location
(`--climate pvgis`) or take yearly totals (`--climate GHI,DHI`).

## Consequences

- An open flat roof now gets exactly the measured value (1,281 kWh/m² in Vienna). A 35°
  south-facing panel gets 1,436, against PVGIS's own 1,476 for that plane: 2.7% low. The gap is
  the isotropic sky model. PVGIS brightens the sky near the sun, which favours tilted panels.
- Within a month, clouds are assumed to be spread evenly over the hours. A place with cloudy
  mornings and clear afternoons will have its east- and west-facing roofs slightly misjudged.
- PVGIS has no CORS headers, so live regions in the browser stay on clear sky and say so on
  screen.
- Without a climate everything works as before, so terrain analyses are unchanged.
