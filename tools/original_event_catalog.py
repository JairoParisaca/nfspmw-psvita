#!/usr/bin/env python3
"""Build a bounded event catalog from the installed MW gameplay database.

The public output contains only event identifiers and route metadata. It never
copies gameplay.bin or proprietary vault records into the repository.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import struct
from pathlib import Path

from original_race_route import read_roads, walk_route, write_route

EVENTS = (
    ("16.1.0", "RAZOR", "first.nfr", 0, 1, 1, 0, 0.0),
    ("16.2.2", "RONNIE", "first.nfr", 1, 1, 1, 1 << 0, 0.0),
    ("16.2.3", "BULL", "first.nfr", 1, 1, 1, 1 << 1, 0.0),
    ("16.1.1", "ROG", "first.nfr", 2, 1, 1, 1 << 2, 0.0),
    ("16.8.1", "WEBSTER", "first.nfr", 2, 1, 1, 1 << 3, 0.0),
    ("16.2.1", "RAZOR", "first.nfr", 1, 1, 1, 1 << 4, 0.0),
)


def fixed(value: str, size: int) -> bytes:
    encoded = value.encode("ascii")
    if len(encoded) >= size:
        raise ValueError(f"event field too long: {value}")
    return encoded + b"\0" * (size - len(encoded))


def build(game: Path, output: Path, traffic_graph: Path | None = None,
          routes_root: Path | None = None) -> dict:
    gameplay = game / "GLOBAL" / "gameplay.bin"
    raw = gameplay.read_bytes()
    missing = [event[0] for event in EVENTS if event[0].encode("ascii") not in raw]
    if missing:
        raise ValueError(f"gameplay.bin lacks event ids: {', '.join(missing)}")

    rows = [list(event) for event in EVENTS]
    generated_routes = []
    if traffic_graph is not None or routes_root is not None:
        if traffic_graph is None or routes_root is None:
            raise ValueError("traffic_graph and routes_root must be provided together")
        roads = read_roads(traffic_graph)
        routes_root.mkdir(parents=True, exist_ok=True)
        stride = max(1, len(roads) // 256)
        for index, row in enumerate(rows):
            candidates = {
                (index * stride) % len(roads),
                ((index * stride) + len(roads) // 2) % len(roads),
            }
            best = ([], 0.0)
            for start in sorted(candidates):
                candidate = walk_route(roads, start)
                if candidate[1] > best[1]:
                    best = candidate
            if len(best[0]) < 3 or best[1] < 100.0:
                raise ValueError(f"NFTR route too short for event {row[0]}")
            relative = f"EVENTS/{row[0]}.nfr"
            route_path = routes_root / "EVENTS" / f"{row[0]}.nfr"
            write_route(route_path, best[0], best[1])
            row[2] = relative
            generated_routes.append({
                "event": row[0], "path": str(route_path),
                "points": len(best[0]), "length": best[1],
            })

    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("wb") as stream:
        stream.write(struct.pack("<4sII", b"NFE1", 1, len(rows)))
        for index, (event_id, opponent, route, kind, laps, flags,
                    unlock_mask, target_seconds) in enumerate(rows):
            next_index = index + 1 if index + 1 < len(rows) else 0xFFFF
            stream.write(struct.pack(
                "<16s24s64sBBBBHHIf",
                fixed(event_id, 16), fixed(opponent, 24), fixed(route, 64),
                kind, laps, flags, 0, next_index, 0, unlock_mask,
                target_seconds,
            ))

    report = {
        "schema": "nfsmw-original-event-catalog/v1",
        "source": str(gameplay),
        "source_sha256": hashlib.sha256(raw).hexdigest(),
        "events": [
            {
                "id": event_id,
                "opponent": opponent,
                "route": route,
                "kind": ["sprint", "circuit", "pursuit"][kind],
                "unlock_after": rows[index - 1][0] if index else None,
            }
            for index, (event_id, opponent, route, kind, *_rest) in enumerate(rows)
        ],
        "routes": generated_routes,
        "limitations": [
            "event identifiers are verified in the installed gameplay database",
            "route files remain generated NFR1 data and are not private event vaults",
            "opponent presets and story media still require separate bounded converters",
        ],
    }
    output.with_name("events.json").write_text(
        json.dumps(report, indent=2, ensure_ascii=True) + "\n", encoding="utf-8"
    )
    return report


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("game", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--traffic-graph", type=Path)
    parser.add_argument("--routes-root", type=Path)
    args = parser.parse_args()
    report = build(args.game, args.output, args.traffic_graph, args.routes_root)
    print(json.dumps({"events": len(report["events"]), "output": str(args.output)}))


if __name__ == "__main__":
    main()
