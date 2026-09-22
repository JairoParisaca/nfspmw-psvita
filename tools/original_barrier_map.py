#!/usr/bin/env python3
"""Convert verified world-barrier instance bindings to an NFB1/v2 map.

The world exporter writes spatial candidates but deliberately does not guess
which candidate belongs to a private ``BARRIER_SPLINE_*`` identifier. This
tool keeps that association explicit: a small JSON binding names the event,
spline and candidate record, then the converter projects the candidate onto
the event's NFR1 route and writes the route fraction consumed by
``original_event_catalog.py --barrier-map``.
"""

from __future__ import annotations

import argparse
import json
import math
import struct
import sys
from pathlib import Path
from typing import Any


NFR_HEADER = struct.Struct("<4sIII5f")
POINT = struct.Struct("<3f")


def read_route(path: Path) -> list[tuple[float, float, float]]:
    data = path.read_bytes()
    if len(data) < NFR_HEADER.size:
        raise ValueError(f"route header is truncated: {path}")
    magic, version, point_count, gate_count, *_ = NFR_HEADER.unpack_from(data)
    if magic != b"NFR1" or version not in (1, 2, 3):
        raise ValueError(f"unsupported NFR1 route: {path}")
    if point_count < 2 or point_count > 4096 or gate_count > 32:
        raise ValueError(f"invalid NFR1 counts: {path}")
    points_offset = NFR_HEADER.size
    points_end = points_offset + point_count * POINT.size
    if points_end > len(data):
        raise ValueError(f"NFR1 points are truncated: {path}")
    points = [POINT.unpack_from(data, points_offset + index * POINT.size)
              for index in range(point_count)]
    if not all(math.isfinite(value) for point in points for value in point):
        raise ValueError(f"NFR1 contains a non-finite point: {path}")
    return points


def nearest_fraction(point: tuple[float, float, float],
                     route: list[tuple[float, float, float]]) \
        -> tuple[float, float]:
    cumulative = [0.0]
    for left, right in zip(route, route[1:]):
        cumulative.append(cumulative[-1] + math.dist(left, right))
    total = cumulative[-1]
    if total <= 0.0:
        raise ValueError("route has zero length")
    best_distance = float("inf")
    best_distance_along = 0.0
    for index, (left, right) in enumerate(zip(route, route[1:])):
        direction = tuple(right[axis] - left[axis] for axis in range(3))
        length_squared = sum(value * value for value in direction)
        if length_squared <= 1e-12:
            continue
        offset = tuple(point[axis] - left[axis] for axis in range(3))
        factor = max(0.0, min(1.0, sum(offset[axis] * direction[axis]
                                        for axis in range(3)) /
                              length_squared))
        projected = tuple(left[axis] + factor * direction[axis]
                          for axis in range(3))
        distance = math.dist(point, projected)
        if distance < best_distance:
            best_distance = distance
            best_distance_along = cumulative[index] + factor * math.sqrt(
                length_squared)
    return best_distance_along / total, best_distance


def load_bindings(path: Path) -> dict[str, dict[str, int]]:
    loaded = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(loaded, dict):
        raise ValueError("bindings must be an event-to-spline object")
    events = loaded.get("events", loaded)
    if not isinstance(events, dict):
        raise ValueError("bindings must be an event-to-spline object")
    result: dict[str, dict[str, int]] = {}
    for event_id, event_map in events.items():
        if not isinstance(event_id, str) or not isinstance(event_map, dict):
            raise ValueError("each binding event must contain an object")
        result[event_id] = {}
        for spline_id, candidate in event_map.items():
            try:
                spline = int(spline_id)
                if isinstance(candidate, dict):
                    candidate = candidate.get("candidate")
                candidate_index = int(candidate)
            except (TypeError, ValueError) as error:
                raise ValueError(
                    f"invalid binding {event_id}/{spline_id}") from error
            if spline <= 0 or candidate_index < 0:
                raise ValueError(f"invalid binding {event_id}/{spline_id}")
            result[event_id][str(spline)] = candidate_index
    return result


def event_routes(events_path: Path, routes_root: Path) \
        -> dict[str, tuple[dict[str, Any], Path]]:
    catalog = json.loads(events_path.read_text(encoding="utf-8"))
    rows = catalog.get("events") if isinstance(catalog, dict) else None
    if not isinstance(rows, list):
        raise ValueError("events.json has no event list")
    result = {}
    for event in rows:
        if not isinstance(event, dict) or not isinstance(event.get("id"), str):
            raise ValueError("events.json contains an invalid event")
        route_name = event.get("route")
        if not isinstance(route_name, str) or not route_name:
            raise ValueError(f"event {event['id']} has no route")
        route_path = routes_root / route_name.replace("/", "\\")
        if not route_path.is_file():
            raise FileNotFoundError(route_path)
        result[event["id"]] = (event, route_path)
    return result


def build(manifest_path: Path, events_path: Path, routes_root: Path,
          bindings_path: Path, output_path: Path, max_distance: float) -> dict:
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    if manifest.get("schema") != "nfsmw-original-event-barriers/v1":
        raise ValueError("unsupported event-barriers manifest")
    records = manifest.get("records")
    if not isinstance(records, list) or len(records) > 100000:
        raise ValueError("event-barriers manifest has invalid records")
    positions = []
    for index, record in enumerate(records):
        if not isinstance(record, dict):
            raise ValueError(f"invalid barrier record {index}")
        raw_position = record.get("position")
        if not isinstance(raw_position, list) or len(raw_position) != 3:
            raise ValueError(f"barrier record {index} has no position")
        position = tuple(float(value) for value in raw_position)
        if not all(math.isfinite(value) for value in position):
            raise ValueError(f"barrier record {index} is non-finite")
        positions.append(position)

    bindings = load_bindings(bindings_path)
    routes = event_routes(events_path, routes_root)
    mapped: dict[str, dict[str, float]] = {}
    mapping_records = []
    for event_id, event_bindings in bindings.items():
        if event_id not in routes:
            raise ValueError(f"binding refers to unknown event {event_id}")
        event, route_path = routes[event_id]
        source_splines = {
            str(item.get("spline_id")) for item in event.get("barriers", [])
            if isinstance(item, dict) and item.get("spline_id") is not None
        }
        route = read_route(route_path)
        for spline_id, candidate_index in event_bindings.items():
            if spline_id not in source_splines:
                raise ValueError(
                    f"spline {spline_id} is not declared by event {event_id}")
            if candidate_index >= len(positions):
                raise ValueError(
                    f"candidate {candidate_index} is outside the manifest")
            fraction, distance = nearest_fraction(positions[candidate_index],
                                                   route)
            if distance > max_distance:
                raise ValueError(
                    f"candidate {candidate_index} is {distance:.2f}m from "
                    f"route {event_id}; increase --max-distance only after review")
            mapped.setdefault(event_id, {})[spline_id] = fraction
            mapping_records.append({
                "event": event_id,
                "spline_id": int(spline_id),
                "candidate": candidate_index,
                "route": str(route_path),
                "fraction": fraction,
                "distance": distance,
                "name": records[candidate_index].get("name", ""),
            })

    report = {
        "schema": "nfsmw-original-barrier-map/v1",
        "source_manifest": str(manifest_path),
        "source_events": str(events_path),
        "max_distance": max_distance,
        "mapped": len(mapping_records),
        "events": mapped,
        "records": mapping_records,
        "limitations": [
            "candidate bindings are explicit input and are not guessed",
            "route fractions follow the supplied NFR1 geometry",
        ],
    }
    output_path.parent.mkdir(parents=True, exist_ok=True)
    output_path.write_text(json.dumps(report, indent=2), encoding="utf-8")
    return report


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("events", type=Path)
    parser.add_argument("routes_root", type=Path)
    parser.add_argument("bindings", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--max-distance", type=float, default=24.0)
    args = parser.parse_args(argv)
    if not math.isfinite(args.max_distance) or args.max_distance < 0.0:
        parser.error("--max-distance must be a finite non-negative number")
    try:
        report = build(args.manifest, args.events, args.routes_root,
                       args.bindings, args.output, args.max_distance)
    except (OSError, ValueError, TypeError, struct.error) as error:
        print(f"original_barrier_map: {error}", file=sys.stderr)
        return 1
    print(json.dumps(report, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
