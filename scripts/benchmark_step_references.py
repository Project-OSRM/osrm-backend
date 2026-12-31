"""Compare two local osrm-routed servers using the same Germany extract.

Start the base and candidate with --mmap -a MLD -t 1 on ports 5000 and 5001.
Run python3 scripts/benchmark_step_references.py for every ordered city pair,
or pass --pairs 100 for a reproducible sample. Times include HTTP on loopback.
"""

import argparse
import csv
import gzip
import http.client
import itertools
import json
import random
import statistics
import time
from pathlib import Path


def workloads(limit):
    source = Path(__file__).resolve().parents[1] / "test/data/germany-cities.csv"
    with source.open(encoding="utf-8", newline="") as file:
        cities = [
            (float(row["@lon"]), float(row["@lat"]))
            for row in csv.DictReader(file, delimiter="\t")
        ]
    local = [((x, y), (x + 0.03, y + 0.01)) for x, y in cities]
    intercity = list(itertools.permutations(cities, 2))
    random.Random(3329).shuffle(intercity)
    yield "local", local, True
    yield "intercity", intercity[:limit], True
    yield "no steps", local, False


def request(connection, path):
    start = time.perf_counter_ns()
    connection.request("GET", path, headers={"Accept-Encoding": "identity"})
    response = connection.getresponse()
    body = response.read()
    elapsed_ms = (time.perf_counter_ns() - start) / 1e6
    if response.status != 200:
        raise RuntimeError(f"{path} returned {response.status}: {body[:200]!r}")
    return body, elapsed_ms


def verify_json(before, after, path):
    result = json.loads(after)
    for route in result["routes"]:
        for leg in route["legs"]:
            for step in leg["steps"]:
                for key, source in [("refs", "ref"), ("exit_refs", "exits")]:
                    labels = (
                        s.strip(" \t\r\n") for s in step.get(source, "").split(";")
                    )
                    expected = [s for s in labels if s]
                    if (key in step) != bool(expected) or step.pop(key, []) != expected:
                        raise ValueError(f"{path} returned inconsistent {key}")
    if result != json.loads(before):
        raise ValueError(f"{path} changed existing response fields")


def compare(servers, routes, fmt, steps, rounds):
    sizes = [0, 0]
    compressed = [0, 0]
    times = [[], []]
    paths = []
    for (x, y), (u, v) in routes:
        coordinates = f"{x:.6f},{y:.6f};{u:.6f},{v:.6f}"
        paths.append(
            f"/route/v1/driving/{coordinates}.{fmt}?steps={str(steps).lower()}"
        )

    for path in paths[:10]:
        for server in servers:
            request(server, path)

    for repeat in range(rounds):
        for i, path in enumerate(paths):
            # Alternate the first server to distribute cache and scheduling effects.
            order = (i + repeat) % 2
            bodies = [None, None]
            for j in (order, 1 - order):
                bodies[j], elapsed = request(servers[j], path)
                times[j].append(elapsed)
            if repeat:
                continue
            if not steps and bodies[0] != bodies[1]:
                raise ValueError(f"{path} changed with steps disabled")
            if fmt == "json" and steps:
                verify_json(*bodies, path)
            for j, body in enumerate(bodies):
                sizes[j] += len(body)
                compressed[j] += len(gzip.compress(body, compresslevel=6, mtime=0))

    for label, (base, candidate) in [("raw", sizes), ("gzip-6", compressed)]:
        print(
            f"  {label} {base} -> {candidate} bytes ({candidate / base - 1:+.2%}, "
            f"{(candidate - base) / len(paths):+.1f} bytes/route)"
        )
    for label, samples in zip(("base", "candidate"), times):
        p95 = statistics.quantiles(samples, n=100, method="inclusive")[94]
        print(f"  {label} median {statistics.median(samples):.3f} ms, p95 {p95:.3f} ms")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", type=int, default=5000)
    parser.add_argument("--candidate", type=int, default=5001)
    parser.add_argument("--pairs", type=int, help="number of intercity routes")
    parser.add_argument("--rounds", type=int, default=1, help="timing repetitions")
    args = parser.parse_args()
    if args.rounds < 1 or (args.pairs is not None and args.pairs < 2):
        parser.error("Use at least one round and two city pairs")
    servers = [
        http.client.HTTPConnection("127.0.0.1", port, timeout=60)
        for port in (args.baseline, args.candidate)
    ]
    try:
        for name, routes, steps in workloads(args.pairs):
            for fmt in ("json", "flatbuffers"):
                print(f"{name}, {fmt}, {len(routes)} routes, base -> candidate", flush=True)
                compare(servers, routes, fmt, steps, args.rounds)
    finally:
        for server in servers:
            server.close()


if __name__ == "__main__":
    main()
