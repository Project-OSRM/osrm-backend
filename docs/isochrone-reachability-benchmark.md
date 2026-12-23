# MLD isochrone reachability benchmark

The benchmark compares the two-pass search kernel with a flat, level-0 weighted
search. Both minimize profile weight and break equal-weight ties by elapsed
travel time. The timed two-pass search includes candidate discovery, target
selection and the weighted search. Dataset loading, index construction,
snapping and result comparison are outside the timed sections. The index is
built from the standard MLD dataset in memory; it does not require a sidecar.

Build the benchmark and prepare a standard MLD dataset. For a full Germany
comparison, use the same Germany PBF snapshot for both runs. For example, from
an existing Release build in `build/isochrone-patch`, run:

```sh
BUILD_DIR=build/isochrone-patch
DATA="$BUILD_DIR/germany/germany"
cmake --build "$BUILD_DIR" \
  --target osrm-extract osrm-partition osrm-customize isochrone-reachability-bench \
  -j "$(nproc --ignore=2)"
mkdir -p "$(dirname "$DATA")"
curl --fail --location --output "$DATA.osm.pbf" \
  https://download.geofabrik.de/europe/germany/germany-261216.osm.pbf
"$BUILD_DIR/osrm-extract" -p profiles/car.lua "$DATA.osm.pbf"
"$BUILD_DIR/osrm-partition" "$DATA.osrm"
"$BUILD_DIR/osrm-customize" "$DATA.osrm"
"$BUILD_DIR/src/benchmarks/isochrone-reachability-bench" "$DATA.osrm" 13.4050 52.5200 both 5
```

The driver snaps once and measures both directions at 60, 300 and 600 seconds.
It reports the median of five timed runs after a warm-up, the settled-state
counts for the reference and each pass, and whether the search had to use the
flat fallback. It checks equality of the in-cutoff labels and the selected
weights and elapsed times on candidate roads, including over-cutoff competitors
and roads with only the far end within an inbound cutoff. An incomplete or
mismatching search fails the run. Both searches have a graph-size node budget
so the reference can finish even when it visits the whole connected component.

Index construction time and combined process peak RSS are printed separately
to standard error. The peak includes both algorithms' workspaces and mapped
pages, so it is not a per-query or per-algorithm memory measurement.

The duration pass can prune only when its transition costs cannot decrease the
road's lower bound. The index checks this separately for each direction; an
unsafe direction uses the same bounded flat search as the reference. The
benchmark treats that as a fallback, not a two-pass speedup.

## Full Germany results

Geofabrik `germany-261216.osm.pbf` (published MD5
`9756ef24b786a19e1379e5e4c0ed6642`), standard car profile, 23,547,756 edge-based
states. Apple M3 Pro, Apple Clang 21, Release with assertions enabled and LTO
disabled. Both algorithms used the same snapped candidates at
`13.4050, 52.5200`. Datapoints are search-only medians of five warm runs; both
passes are included in the two-pass time.

| Direction | Cutoff (s) | Flat (ms) | Two-pass (ms) | Flat settled | Duration pass settled | Weighted pass settled |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Outbound | 60 | 17,773.6 | 2.664 | 23,231,425 | 50 | 4,728 |
| Outbound | 300 | 16,684.8 | 19.918 | 23,231,425 | 8,740 | 26,076 |
| Outbound | 600 | 16,709.1 | 75.160 | 23,231,425 | 50,333 | 79,773 |
| Inbound | 60 | 17,771.0 | 0.269 | 23,234,406 | 41 | 321 |
| Inbound | 300 | 17,469.1 | 18.232 | 23,234,406 | 7,447 | 24,866 |
| Inbound | 600 | 17,562.5 | 67.516 | 23,234,406 | 45,907 | 72,639 |

All six cases matched the flat reference on selected weights and elapsed times,
and none fell back to flat search. The one-time index build took 5.37 s. Peak
process RSS was 3.78 GiB for the combined run, not a per-algorithm figure.
