# Isochrone road geometry (internal)

Road geometry materialization is independent of search and contour generation. It uses the
normal OSRM geometry, segment weight and segment duration data. It does not change the
routing dataset format or add preprocessing. No public service calls it yet.

## Cost and geometry conventions

- A network label gives weight and duration at the first coordinate in legal road order.
  Outbound costs increase along the road; inbound costs decrease along it. Inbound costs can
  include signed turn penalties and are not rounded or clamped to zero by this stage.
- A partial label is anchored at the snapped coordinate, including any approach cost. Its
  position is an index and fraction in the **stored forward** geometry, but its exact prefix
  weight and duration are in **legal travel** order. Outbound keeps the road after the snap;
  inbound keeps the road before it. Both are emitted in legal road order. The approach from
  the input coordinate to the snap is not part of the road geometry.
- The packed geometry ID and stored-forward segment index identify a physical segment in
  either direction. Endpoint fractions identify the covered interval and allow comparison
  between alternatives. Materialization preserves the input label order and does not merge
  a partial label with a network label for a route that re-enters the same road.
- Do not discard over-cutoff labels before comparing alternatives by routing weight. An
  inbound road can cross the cutoff even if its first point is outside it. Also, a slower,
  lower-weight path can suppress a faster path. `clipRoadSegment` clips an already selected
  interval to an inclusive duration cutoff by interpolating along that interval. Durations
  and cutoffs use deciseconds; weights use profile units.
- The materializer takes a segment-visit budget and returns no partial output on error.
  Blocked segments count toward work. This is not a complete request memory or latency limit.
  The later adapter must reject incomplete searches and avoid eagerly expanding the entire
  component. If it narrows geometry work to potentially reachable road intervals, it must
  still retain the alternatives that compete on those intervals.

## Regional benchmark

The benchmark compares the MLD reachability kernel alone with the same kernel followed by
expansion of **every** returned network label, including over-cutoff competitors. Its input
conversion is only a benchmark shim: it excludes snapped fragments (covered by unit tests)
and performs no geometry selection, clipping, rasterization or contour assembly.

From the repository root, build `isochrone-road-geometry-bench` in Release mode with
assertions off and `OSRM_BUILD_BENCHMARKS=ON`. Prepare any regional `.osm.pbf` with normal
MLD preprocessing:

```sh
build_dir=build/release
input=/path/to/bay-area.osm.pbf
base=${input%.osm.pbf}.osrm
cmake --build "$build_dir" --target osrm-extract osrm-partition osrm-customize isochrone-road-geometry-bench
"$build_dir/osrm-extract" -p profiles/car.lua "$input"
"$build_dir/osrm-partition" "$base"
"$build_dir/osrm-customize" "$base"
for direction in outbound inbound; do
    for stage in search geometry; do
        "$build_dir/src/benchmarks/isochrone-road-geometry-bench" \
            "$base" -122.4194 37.7749 "$direction" "$stage" > "$direction-$stage.csv"
    done
done
```

Example: a ~176 MiB buffered San Francisco Bay Area extract (1,491,465 edge-based nodes),
Apple M3 Pro, AppleClang 21, mmap loading, `car.lua`, one query thread, and a 600 s cutoff.
Each direction and mode ran in a separate process, with one warmup and five measured
samples. The table reports medians for time and the process high-water mark for memory.
Dataset loading and snapping are excluded from timing. The combined timing includes input
conversion, but not output destruction.

| Direction | Settled / in cutoff | Segments emitted | Search only | Geometry stage | Search + geometry | Peak RSS, search → combined |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Outbound | 1,480,893 / 28,432 | 7,346,987 | 418 ms | 246 ms | 663 ms | 224 → 1,415 MiB |
| Inbound | 1,481,601 / 26,392 | 7,344,311 | 394 ms | 265 ms | 731 ms | 224 → 1,415 MiB |

The search result vectors retained **24.4 MiB** of capacity in either mode. The combined
mode retained an additional **~79 MiB** of input labels and **576 MiB** in its live output
vector. These are vector-capacity measurements, not process RSS after releasing the query.
Peak RSS also includes the mapped dataset, search workspace and transient allocations. There
is no persistent geometry cache. The benchmark covers a complete search at one settled-node
count per direction, not a Dijkstra-rank curve or an HTTP/concurrency measurement. It shows
why the adapter should not expand all labels eagerly; it is not a production capacity estimate.
