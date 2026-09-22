#!/usr/bin/env python3
"""Build a bounded NFR1 race route from the generated original-road NFTR."""

from __future__ import annotations

import argparse
import json
import math
import struct
from pathlib import Path


ROAD = struct.Struct("<3f3f4I")
HEADER = struct.Struct("<4sII")
POINT = struct.Struct("<3f")
GATE = struct.Struct("<6f")
NO_ROAD = 0xFFFFFFFF
MAX_POINTS = 4096
MAX_GATES = 32


def read_roads(path: Path) -> list[tuple[tuple[float, ...], tuple[int, ...]]]:
    data = path.read_bytes()
    if len(data) < HEADER.size:
        raise ValueError("NFTR header is truncated")
    magic, version, count = HEADER.unpack_from(data)
    if magic != b"NFTR" or version != 1 or count == 0 or count > 65536:
        raise ValueError("unsupported NFTR header")
    expected = HEADER.size + count * ROAD.size
    if len(data) != expected:
        raise ValueError(f"NFTR size mismatch: {len(data)} != {expected}")
    roads = []
    for index in range(count):
        values = ROAD.unpack_from(data, HEADER.size + index * ROAD.size)
        start = values[:3]
        end = values[3:6]
        links = values[6:]
        length = math.hypot(end[0] - start[0], end[1] - start[1])
        if not all(math.isfinite(value) for value in values[:6]) or length < 0.05:
            raise ValueError(f"invalid road segment at index {index}")
        roads.append((values[:6], links))
    if not roads:
        raise ValueError("NFTR has no usable roads")
    return roads


def walk_route(roads: list[tuple[tuple[float, ...], tuple[int, ...]]],
               start: int) -> tuple[list[tuple[float, float, float]], float]:
    points: list[tuple[float, float, float]] = []
    visited: set[int] = set()
    current = start
    total = 0.0
    while len(points) < MAX_POINTS and total < 2000.0:
        if current < 0 or current >= len(roads):
            break
        visited.add(current)
        values, links = roads[current]
        begin = (values[0], values[1], values[2])
        end = (values[3], values[4], values[5])
        if not points:
            points.append(begin)
        points.append(end)
        total += math.hypot(end[0] - begin[0], end[1] - begin[1])
        choices = [link for link in links
                   if link != NO_ROAD and link != current]
        if not choices:
            break
        # Prefer a longer continuation to avoid getting trapped in tiny
        # scenery branches, while retaining deterministic tie breaking. Once
        # the walk exhausts new links it may revisit a bounded cycle; this
        # gives a useful race distance even for a short smoke graph.
        fresh = [link for link in choices if link not in visited]
        if fresh:
            choices = fresh
        current = max(
            choices,
            key=lambda link: (
                math.hypot(roads[link][0][3] - roads[link][0][0],
                           roads[link][0][4] - roads[link][0][1]),
                -link,
            ),
        )
    return points, total


def choose_route(roads: list[tuple[tuple[float, ...], tuple[int, ...]]]) \
        -> tuple[list[tuple[float, float, float]], float]:
    # Sampling starts across the graph is enough because the graph is already
    # spatially connected; the best walk is retained under the fixed NFR1
    # point budget.
    candidates = {0, len(roads) - 1}
    stride = max(1, len(roads) // 256)
    candidates.update(range(0, len(roads), stride))
    best: tuple[list[tuple[float, float, float]], float] = ([], 0.0)
    for start in sorted(candidates):
        route = walk_route(roads, start)
        if route[1] > best[1]:
            best = route
    if len(best[0]) >= 3 and best[1] < 100.0:
        # A small -MaxInstances smoke pack can contain only a short road
        # fragment. Walk that fragment back and forth so the NFR1 validator
        # still receives a legal route without inventing coordinates.
        base = best[0]
        extended = list(base)
        reverse = True
        while len(extended) < MAX_POINTS:
            continuation = list(reversed(base[:-1])) if reverse else base[1:]
            extended.extend(continuation)
            reverse = not reverse
            length = sum(math.hypot(
                right[0] - left[0], right[1] - left[1])
                for left, right in zip(extended, extended[1:]))
            if length >= 100.0:
                best = (extended, length)
                break
    if len(best[0]) < 3 or best[1] < 100.0:
        raise ValueError("NFTR did not yield a route longer than 100 metres")
    return best


def write_route(output: Path, points: list[tuple[float, float, float]],
                total: float) -> None:
    gate_count = min(MAX_GATES, max(4, int(total // 250.0)))
    gate_count = min(gate_count, len(points) - 1)
    cumulative = [0.0]
    for left, right in zip(points, points[1:]):
        cumulative.append(cumulative[-1] + math.hypot(
            right[0] - left[0], right[1] - left[1]))
    total = cumulative[-1]
    gates = []
    for index in range(1, gate_count + 1):
        distance = total * index / (gate_count + 1)
        segment = min(
            range(len(cumulative) - 1),
            key=lambda candidate: abs(cumulative[candidate] - distance),
        )
        point = points[segment]
        gates.append((point[0], point[1], point[2], 12.0, distance, 15.0))
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("wb") as stream:
        stream.write(struct.pack(
            "<4sIII5f", b"NFR1", 3, len(points), len(gates),
            0.0, 0.0, 3.0, min(120.0, total * 0.15), 3.2))
        for point in points:
            stream.write(POINT.pack(*point))
        for gate in gates:
            stream.write(GATE.pack(*gate))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("traffic_graph", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    roads = read_roads(args.traffic_graph)
    points, total = choose_route(roads)
    write_route(args.output, points, total)
    print(json.dumps({
        "schema": "nfsmw-original-race-route/v1",
        "source": str(args.traffic_graph),
        "output": str(args.output),
        "roads": len(roads),
        "points": len(points),
        "gates": min(MAX_GATES, max(4, int(total // 250.0))),
        "length": total,
        "limitations": [
            "route follows the derived road graph rather than private event markers",
            "checkpoint positions are evenly spaced along the selected walk",
            "short smoke graphs may repeat a bounded road cycle to reach race distance",
            "opponent metadata is provisional",
        ],
    }, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
