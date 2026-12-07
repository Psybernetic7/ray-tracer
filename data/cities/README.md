# Bundled cities

Each city block used by `rt-cli --city NAME` and the browser app has two files:

- `NAME.json`: every building and building part in the square, from the
  [Overpass API](https://overpass-api.de/), using the query in `engine/city/osm.h`
  (`overpass_query`). The response is compacted: whitespace and the `nodes` and `bounds`
  fields are removed, and nothing else changes.
- `NAME.png`: the ground elevation, a 512×512 Terrarium crop from AWS Terrain Tiles, written
  by `rt-cli --city NAME --res 512 --save-dem NAME.png`.

| City | Centre | Square | Buildings with a measured height |
|---|---|---|---|
| `vienna` | 48.2085 N, 16.3721 E | 400 m | 255 of 273 |
| `manhattan` | 40.7505 N, 73.9860 W | 500 m | 394 of 416 |
| `sf-russian-hill` | 37.8010 N, 122.4190 W | 500 m | 453 of 529 |

These blocks were chosen for their height coverage. In most cities few OSM buildings carry a
`height` tag: in Zurich's old town only 13 of 402 did, which is why it was not used.

Fetched on 6 December 2026.

## Climate

Each city's solar estimates are calibrated to its measured sunshine: mean monthly global and
diffuse irradiation on level ground, from the EU's
[PVGIS](https://re.jrc.ec.europa.eu/pvg_tools/) `MRcalc` tool. The values are written into
`engine/city/cities.h`.

| City | Database | Years | Global, kWh/m²/yr | Diffuse share |
|---|---|---|---|---|
| `vienna` | PVGIS-SARAH2 | 2015–2020 | 1,281 | 45% |
| `manhattan` | PVGIS-NSRDB | 2010–2015 | 1,427 | 43% |
| `sf-russian-hill` | PVGIS-NSRDB | 2010–2015 | 1,806 | 27% |

A clear sky every day would give Vienna about 1,860 kWh/m², 45% too much. With the climate
applied, an open flat roof gets the measured 1,281, and a 35° south-facing panel gets 1,436,
against the 1,476 PVGIS itself computes for that plane (−2.7%). The gap comes from the isotropic
sky model: PVGIS brightens the sky around the sun, which favours tilted panels.

PVGIS © European Union, 2001–2026.

## Licence

Building data © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright),
available under the [Open Database License (ODbL) 1.0](https://opendatacommons.org/licenses/odbl/).
The JSON files here are extracts of that database and remain under the ODbL. Anything rendered
from them must credit OpenStreetMap; the CLI prints the credit and the browser app shows it.

The elevation is credited in the main README.
