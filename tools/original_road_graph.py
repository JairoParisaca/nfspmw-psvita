#!/usr/bin/env python3
"""Build a bounded NFTR graph from the exported road triangles.

The world exporter already classifies road geometry from the original
STREAML2RA.BUN. This tool derives a coarse, deterministic navigation graph
from those triangles so the runtime can exercise the same TrafficGraph API as
the reference port without importing Karl's private road patch.
"""

from __future__ import annotations

import argparse
import json
import math
import struct
import sys
from pathlib import Path


TRIANGLE = struct.Struct("<9fI")
UV_RECORD = struct.Struct("<4f3I")
INDEX = struct.Struct("<iiIII")
MAX_ROADS = 65536
MAX_NODES = 65536
SPACINGS = (16.0, 24.0, 32.0, 48.0, 64.0)
NEIGHBOURS = tuple(
    (dx, dy)
    for dx in (-1, 0, 1)
    for dy in (-1, 0, 1)
    if dx != 0 or dy != 0
)


def grid_key(value: float, spacing: float) -> int:
    return math.floor(value / spacing + 0.5)


def read_index(root: Path) -> tuple[int, list[tuple[int, int, int, int, int]]]:
    raw = (root / "world.nfi").read_bytes()
    if len(raw) < 16 or raw[:4] != b"NFWI":
        raise ValueError("world.nfi has no NFWI header")
    version, cell, count = struct.unpack_from("<III", raw, 4)
    if version not in (2, 3) or cell != 128 or count == 0:
        raise ValueError("unsupported NFWI version/cell")
    expected = 16 + count * INDEX.size
    if len(raw) != expected:
        raise ValueError(f"world.nfi size mismatch: {len(raw)} != {expected}")
    entries = [INDEX.unpack_from(raw, 16 + i * INDEX.size)
               for i in range(count)]
    return version, entries


def road_centroids(root: Path) -> tuple[int, int, list[tuple[float, float, float]]]:
    version, entries = read_index(root)
    pack = root / "world.nfp"
    centroids: list[tuple[float, float, float]] = []
    with pack.open("rb") as stream:
        for x, y, world_count, road_count, offset in entries:
            if road_count == 0:
                continue
            stream.seek(offset)
            header = stream.read(16)
            if len(header) != 16:
                raise ValueError(f"short tile header at {offset}")
            tile_magic, tile_version, tile_world, tile_road = struct.unpack(
                "<4sIII", header)
            if (tile_magic, tile_version, tile_world, tile_road) != (
                    b"NFWT", 2 if version == 3 else 1,
                    world_count, road_count):
                raise ValueError("world.nfi/world.nfp tile mismatch")
            # Version 3 stores a UV/material record after each world triangle;
            # it is 28 bytes, not another triangle-sized record.
            stream.seek(world_count * TRIANGLE.size, 1)
            if version == 3:
                stream.seek(world_count * UV_RECORD.size, 1)
            for _ in range(road_count):
                raw = stream.read(TRIANGLE.size)
                if len(raw) != TRIANGLE.size:
                    raise ValueError("short road triangle")
                values = TRIANGLE.unpack(raw)
                centroids.append((
                    (values[0] + values[3] + values[6]) / 3.0,
                    (values[1] + values[4] + values[7]) / 3.0,
                    (values[2] + values[5] + values[8]) / 3.0,
                ))
    return version, len(entries), centroids


def build_nodes(centroids: list[tuple[float, float, float]],
                spacing: float) -> dict[tuple[int, int], list[float]]:
    nodes: dict[tuple[int, int], list[float]] = {}
    for x, y, z in centroids:
        key = (grid_key(x, spacing), grid_key(y, spacing))
        item = nodes.get(key)
        if item is None:
            nodes[key] = [x, y, z, 1.0]
        else:
            item[0] += x
            item[1] += y
            item[2] += z
            item[3] += 1.0
    return nodes


def make_graph(nodes: dict[tuple[int, int], list[float]], spacing: float,
               max_roads: int) -> list[tuple[float, float, float, float, float,
                                                float, list[int]]]:
    keys = sorted(nodes)
    positions = {
        key: (value[0] / value[3], value[1] / value[3], value[2] / value[3])
        for key, value in nodes.items()
    }
    neighbours: dict[tuple[int, int], list[tuple[int, int]]] = {}
    for key in keys:
        x, y, z = positions[key]
        candidates: list[tuple[float, tuple[int, int]]] = []
        for dx, dy in NEIGHBOURS:
            other_key = (key[0] + dx, key[1] + dy)
            other = positions.get(other_key)
            if other is None or abs(other[2] - z) > 8.0:
                continue
            distance = (other[0] - x) ** 2 + (other[1] - y) ** 2
            candidates.append((distance, other_key))
        candidates.sort(key=lambda item: (item[0], item[1]))
        neighbours[key] = [other for _, other in candidates[:4]]

    edges: list[tuple[tuple[int, int], tuple[int, int]]] = []
    for key in keys:
        for other in neighbours[key]:
            edges.append((key, other))
    if len(edges) > max_roads:
        raise ValueError(
            f"road graph exceeds NFTR capacity: {len(edges)} > {max_roads}")
    outgoing: dict[tuple[int, int], list[int]] = {}
    for index, (start, _) in enumerate(edges):
        outgoing.setdefault(start, []).append(index)

    result = []
    for start, end in edges:
        sx, sy, sz = positions[start]
        ex, ey, ez = positions[end]
        next_index = outgoing[end][0] if outgoing.get(end) else 0xffffffff
        result.append((sx, sy, sz, ex, ey, ez, [next_index,
                                                  0xffffffff,
                                                  0xffffffff,
                                                  0xffffffff]))
    return result


def write_nftr(output: Path, roads: list[tuple[float, float, float, float,
                                                float, float, list[int]]]) -> None:
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("wb") as stream:
        stream.write(struct.pack("<4sII", b"NFTR", 1, len(roads)))
        for sx, sy, sz, ex, ey, ez, next_indices in roads:
            stream.write(struct.pack("<3f3f4I", sx, sy, sz, ex, ey, ez,
                                     *next_indices))


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("world_root", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args(argv)
    try:
        version, tile_count, centroids = road_centroids(args.world_root)
        if not centroids:
            raise ValueError("world pack contains no road triangles")
        selected_spacing = None
        nodes = None
        for spacing in SPACINGS:
            candidate = build_nodes(centroids, spacing)
            if len(candidate) <= MAX_NODES:
                try:
                    candidate_roads = make_graph(candidate, spacing, MAX_ROADS)
                except ValueError:
                    continue
                if candidate_roads:
                    selected_spacing = spacing
                    nodes = candidate
                    roads = candidate_roads
                    break
        if selected_spacing is None or nodes is None:
            raise ValueError("road graph cannot fit the bounded node budget")
        if not roads:
            raise ValueError("road graph has no connected segments")
        write_nftr(args.output, roads)
        report = {
            "schema": "nfsmw-original-road-graph/v1",
            "source": str(args.world_root),
            "output": str(args.output),
            "nfw_version": version,
            "tiles": tile_count,
            "road_triangles": len(centroids),
            "spacing": selected_spacing,
            "nodes": len(nodes),
            "roads": len(roads),
            "max_next": 1,
            "max_nodes": MAX_NODES,
            "max_roads": MAX_ROADS,
            "limitations": [
                "coarse graph derived from exported road surfaces",
                "junction semantics are inferred from grid neighbours",
                "dynamic event and police route metadata are not included",
            ],
        }
        print(json.dumps(report, indent=2))
        return 0
    except (OSError, ValueError, struct.error) as error:
        print(f"original_road_graph: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
