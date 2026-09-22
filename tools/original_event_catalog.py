#!/usr/bin/env python3
"""Build a bounded event catalog from the installed MW gameplay database.

The public output contains only event identifiers and route metadata. It never
copies gameplay.bin or proprietary vault records into the repository.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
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

PROFILE_RE = re.compile(r"^16_[A-Za-z0-9_]+$")
EVENT_ID_RE = re.compile(r"^\d+\.\d+\.\d+$")
BARRIER_RE = re.compile(r"^\*?BARRIER_SPLINE_(\d+)$")
MODE_NAMES = {
    "cashgrab", "circuit", "drag", "knockout", "lapknockout",
    "outrun", "sprint", "speedtraprace", "tollboothrace",
}


def printable_runs(data: bytes, begin: int, end: int) -> list[tuple[int, str]]:
    """Return bounded ASCII runs around an event record.

    gameplay.bin contains a compact string table beside the event records.
    Reading only this window keeps the extractor independent of the private
    binary layout while still proving which source profile/mode surrounds an
    event identifier.
    """
    runs: list[tuple[int, str]] = []
    cursor = max(0, begin)
    end = min(len(data), end)
    while cursor < end:
        while cursor < end and not 0x20 <= data[cursor] <= 0x7E:
            cursor += 1
        start = cursor
        while cursor < end and 0x20 <= data[cursor] <= 0x7E:
            cursor += 1
        if cursor - start >= 4:
            runs.append((start, data[start:cursor].decode("ascii")))
    return runs


def source_metadata(data: bytes, event_id: str) -> dict:
    """Extract the source profile and nearby mode without copying gameplay."""
    encoded = event_id.encode("ascii")
    offset = data.find(encoded)
    if offset < 0:
        raise ValueError(f"event id missing from gameplay.bin: {event_id}")
    before = printable_runs(data, offset - 0x180, offset)
    after = printable_runs(data, offset + len(encoded), offset + 0x180)
    profiles = [text for _, text in before if PROFILE_RE.match(text)]
    modes = [text for _, text in after if text in MODE_NAMES]
    profile = profiles[-1] if profiles else ""
    mode = ""
    # The profile immediately preceding the id is the strongest association.
    # A later mode-table string can belong to the next record, so only use it
    # when the profile itself does not carry a mode name.
    for candidate in MODE_NAMES:
        if candidate in profile:
            mode = candidate
            break
    if not mode and modes:
        mode = modes[0]
    barriers = []
    for _, text in after:
        if EVENT_ID_RE.match(text):
            break
        match = BARRIER_RE.match(text)
        if match is None:
            continue
        spline_id = int(match.group(1))
        if 0 < spline_id <= 0xFFFFFFFF and len(barriers) < 32:
            barriers.append({
                "spline_id": spline_id,
                "active": not text.startswith("*"),
            })
    return {
        "source_offset": offset,
        "source_profile": profile,
        "source_mode": mode,
        "barriers": barriers,
        "metadata_verified": bool(profile or mode),
    }


def stable_seed(text: str) -> int:
    value = 2166136261
    for byte in text.encode("ascii", "ignore"):
        value = ((value ^ byte) * 16777619) & 0xFFFFFFFF
    return value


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

    metadata = {event[0]: source_metadata(raw, event[0]) for event in EVENTS}
    rows = [list(event) for event in EVENTS]
    for row in rows:
        source = metadata[row[0]]
        # Preserve the authored story flag and annotate which parts of the
        # original string table were verified. Runtime consumers can ignore
        # these bits; reports and future marker converters can use them.
        if source["source_profile"]:
            row[5] |= 1 << 1
        if source["source_mode"]:
            row[5] |= 1 << 2
    generated_routes = []
    if traffic_graph is not None or routes_root is not None:
        if traffic_graph is None or routes_root is None:
            raise ValueError("traffic_graph and routes_root must be provided together")
        roads = read_roads(traffic_graph)
        routes_root.mkdir(parents=True, exist_ok=True)
        stride = max(1, len(roads) // 256)
        for index, row in enumerate(rows):
            source = metadata[row[0]]
            seed = stable_seed("{}:{}:{}".format(
                row[0], source["source_profile"], source["source_mode"]))
            candidates = {
                seed % len(roads),
                (seed // max(1, stride) + len(roads) // 2) % len(roads),
                (index * stride) % len(roads),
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

    # Keep event-specific spline references in an optional sidecar. The
    # runtime can load these identifiers without needing the private spline
    # instance layout; a later converter can map them to world coordinates.
    barrier_output = output.with_name("events.nfb")
    with barrier_output.open("wb") as stream:
        stream.write(struct.pack("<4sII", b"NFB1", 1, len(rows)))
        for event_id, *_ in rows:
            barriers = metadata[event_id]["barriers"][:32]
            stream.write(fixed(event_id, 16))
            stream.write(struct.pack("<B3x", len(barriers)))
            ids = [item["spline_id"] for item in barriers]
            active = [1 if item["active"] else 0 for item in barriers]
            stream.write(struct.pack("<32I", *(ids + [0] * (32 - len(ids)))))
            stream.write(bytes(active + [0] * (32 - len(active))))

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
                **metadata[event_id],
            }
            for index, (event_id, opponent, route, kind, *_rest) in enumerate(rows)
        ],
        "routes": generated_routes,
        "limitations": [
            "event identifiers and nearby source profiles are verified in the installed gameplay database",
            "route files remain generated NFR1 data and are not private event vaults",
            "barrier spline identifiers are verified but still require world-instance mapping",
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
