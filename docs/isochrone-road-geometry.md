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
  The [MLD search adapter](#mld-search-adapter) rejects incomplete searches and limits
  expansion to roads that could contribute within the cutoff.

## Regional benchmark

The benchmark compares the MLD reachability kernel alone (`search`), eager expansion of
**every** returned network label (`geometry`), and the MLD search adapter (`adapter`). The
`geometry` baseline excludes snapped fragments; the adapter includes them. No mode performs
weight reconciliation, final clipping, rasterization or contour assembly.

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
    for stage in search geometry adapter raster service; do
        "$build_dir/src/benchmarks/isochrone-road-geometry-bench" \
            "$base" -122.4194 37.7749 "$direction" "$stage" > "$direction-$stage.csv"
    done
done
```

Example: a ~176 MiB buffered San Francisco Bay Area extract (1,491,465 edge-based nodes),
Apple M3 Pro, AppleClang 21, mmap loading, `car.lua`, one query thread, and a 600 s cutoff.
Each direction and mode ran in a separate process, with one warmup and five measured
samples. The table reports medians for time and the process high-water mark for memory.
Dataset loading and snapping are excluded from timing. Combined timings include conversion
of the search result but not output destruction. The eager-stage column times materialization
only; the adapter-stage column also includes selecting and converting labels.

| Direction | Settled / in cutoff | Road segments, eager → adapter | Search only | Stage, eager → adapter | Combined, eager → adapter | Peak RSS, search / eager / adapter |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Outbound | 1,480,893 / 28,432 | 7,346,987 → 154,860 | 413 ms | 239 → 36 ms | 670 → 452 ms | 224 / 1,415 / 263 MiB |
| Inbound | 1,481,601 / 26,392 | 7,344,311 → 149,846 | 458 ms | 213 → 126 ms | 616 → 513 ms | 224 / 1,415 / 267 MiB |

The search result vectors retained **24.4 MiB** of capacity in all modes. Eager mode also
allocated about **79 MiB** of input labels and retained **576 MiB** of output vector capacity.
The adapter retained **18 MiB** of output vector capacity; its temporary candidate and label
storage is released on return. These are live vector capacities, not RSS after releasing the
query. Peak RSS also includes the mapped dataset, search workspace and transient allocations.
No geometry cache persists across requests. These are complete searches at one settled-node
count per direction, not a Dijkstra-rank curve or an HTTP/concurrency measurement. Search
work is unchanged, so this is not an endpoint capacity estimate.

## MLD search adapter

`materializeSearchGeometry` consumes a completed native MLD reachability result together
with the same facade, phantom candidates and direction used by search. Search exhaustion
and arithmetic failure are distinguished and rejected before any facade access.

The adapter first identifies candidate packed geometry IDs. An outbound network label can
qualify at its legal start; an inbound label can qualify at its legal end after subtracting
road segment durations. A snapped fragment can qualify at the snap once its approach is
charged. This is a conservative test: an entire physical road can be admitted even if only
one of its intervals can reach the cutoff. A second pass keeps **all** labels on each
candidate road, including opposite directions and over-cutoff competitors. The adapter
does not reorder labels within either search cohort, choose a winner, or clip road intervals.

Valid, nonexcluded snap directions become separate partial labels. They use the exact
per-segment phantom weight and duration, without charging whole-road prefix offsets again.
Charged off-road approaches are returned separately in legal travel order. A real network
label that re-enters the same road is not replaced by the virtual snap.

The caller supplies independent limits on input records (both label cohorts and all
phantoms), segment duration probes, and materialization visits. All errors return empty
road and approach output. The adapter does not bound the search that produced its input,
and these limits are not a process memory or concurrency guarantee.

## Cell contours

`buildCellContours` traces the exact union of cells at or below an inclusive cutoff. It
preserves four-connected components and holes, including boundaries that meet at a corner.
Output uses closed, canonical grid-coordinate rings, counterclockwise for exteriors and
clockwise for holes. Collinear vertices are omitted; no other simplification is performed.
The bounded overload rejects invalid grids and returns no partial geometry when the closed
rings exceed the output coordinate limit. Callers must bound grid cells before building contours.

Run `isochrone-road-geometry-bench contours` to measure this stage in isolation on a
synthetic 1.2 million-cell regional-sized grid with holes. On the Apple M3 Pro Release build,
five warm samples had a median of **12.0 ms**; the 6,989 output coordinates retained
**176 KiB** of ring-vector capacity at **33.4 MiB** process peak RSS. PR 4 has no geographic
input path; the rasterization step benchmarks real regional geometry through both stages.

## Road rasterization

Road intervals compete only when they share a physical geometry ID and segment index.
The lower profile weight wins at each position; ties keep input order, not the shorter
elapsed duration. Only then are winning intervals clipped at the maximum duration. A
request-local metre grid stores the minimum selected duration among roads or approaches
that reach each cell. Grid dimensions are checked before allocation, and a separate
step limit covers interval comparisons, splits, and cell writes. The grid is a coverage
approximation, not an exact geofence. Boundary wrapping and polar grids are unsupported.

The `raster` benchmark mode adds rasterization and one contour to the adapter benchmark
above. With the same 600 s Bay Area query and a 100 m grid, five warm runs on Apple M3 Pro
measured the following medians. RSS includes search. Combined timings vary across runs;
use the stage timings to isolate the added work.

| Direction | Grid cells | Rasterization | Cell contours | Search + adapter | Through contours | Grid capacity | Peak RSS, adapter → raster |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Outbound | 15,540 | 20.2 ms | 0.25 ms | 473 ms | 500 ms | 121 KiB | 262.9 → 263.2 MiB |
| Inbound | 13,992 | 18.6 ms | 0.23 ms | 600 ms | 573 ms | 109 KiB | 266.8 → 267.1 MiB |

## Service benchmark

The `service` benchmark mode runs the public C++ API, including snapping, all search and
geometry stages, GeoJSON construction, and serialization. It excludes dataset loading,
HTTP transport, and output destruction. On the same Bay Area MLD dataset, one 600 s contour
with the default 100 m cells gave the following medians over five warm samples:

| Direction | C++ service + serialization | Serialization alone | GeoJSON bytes | Peak RSS |
| --- | ---: | ---: | ---: | ---: |
| Outbound | 482 ms | 0.14 ms | 27,660 | 264 MiB |
| Inbound | 587 ms | 0.12 ms | 23,486 | 268 MiB |

For the previous pipeline-only run, see [Road rasterization](#road-rasterization).
These independent runs include variation in search time; the difference in their medians
is not a measurement of wrapper overhead. Peak RSS includes the process and dataset.
The JSON byte counts are serialized output sizes, not allocator or per-request RSS figures.
