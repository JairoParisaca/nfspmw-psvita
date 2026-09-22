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

# These keys are the generated AttribSys keys for the ``gameplay`` class.
# They are kept here instead of importing Karl's preparation scripts so the
# converter stays stdlib-only and can validate the user's own VPAK directly.
# The corresponding declarations are public in the fixed nfsmw reference
# header; only the small subset needed for the event runtime is decoded.
GAMEPLAY_CLASS = 0x5CEA9D46
GAMEPLAY_FIELDS = {
    "EventID": 0xA78403EC,
    "Name": 0x3E225EC1,
    "PresetRide": 0x416A8409,
    "gameplayvault": 0x93FD9FDA,
    "PostRaceActivity": 0x64273C71,
    "RestartActivity": 0xDC44BD08,
    "UnlockRaces": 0xFC8995C8,
    "NumLaps": 0x0EBDC165,
    "SkillLevel": 0x3B798AA2,
    "DifficultyLevel": 0x88A7E3BE,
    "MinimumAIPerformance": 0xB1ECE070,
    "CatchUp": 0x10DB04E6,
    "CatchUpDerivative": 0x515AA4E4,
    "CatchUpIntegral": 0x4545AB74,
    "RivalBestTime": 0xF9120D73,
    "Opponents": 0x5839FA1A,
    "Checkpoint": 0x34AAE3FC,
    "Barriers": 0xE244F26B,
    "racestart": 0xE43B2CCC,
    "racefinish": 0xB0A24ADC,
    "StartPercent": 0xE0D01505,
    "StartTime": 0x839602AB,
    "InitialPlayerSpeed": 0x3A0E4B19,
    "DoCountdown": 0x3E33DA0F,
    "RollingStart": 0xB809D19C,
}
FIELD_NAMES = {value: name for name, value in GAMEPLAY_FIELDS.items()}
TEXT_FIELDS = {"EventID", "Name", "PresetRide", "gameplayvault"}
FLOAT_FIELDS = {
    "MinimumAIPerformance", "CatchUpDerivative", "CatchUpIntegral",
    "RivalBestTime", "StartPercent", "StartTime", "InitialPlayerSpeed",
}
BOOL_FIELDS = {"CatchUp", "DoCountdown", "RollingStart"}
ARRAY_FIELDS = {"Opponents", "Checkpoint", "Barriers"}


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


def _vpak_chunks(data: bytes, begin: int = 0, end: int | None = None):
    """Yield bounded VLT chunks (the size includes the eight-byte header)."""
    end = len(data) if end is None else end
    cursor = begin
    while cursor < end:
        if cursor + 8 > end:
            raise ValueError("gameplay.bin truncated VLT chunk")
        tag, size = struct.unpack_from("<II", data, cursor)
        if size < 8 or cursor + size > end:
            raise ValueError("gameplay.bin VLT chunk outside entry")
        yield tag, cursor + 8, cursor + size
        cursor += size


def _cstring(data: bytearray, offset: int) -> str | None:
    if offset < 0 or offset >= len(data):
        return None
    end = data.find(b"\0", offset, min(len(data), offset + 1024))
    if end < 0:
        return None
    try:
        return data[offset:end].decode("ascii")
    except UnicodeDecodeError:
        return None


def _decode_gameplay_fields(raw: bytearray, vlt: bytearray, offset: int,
                            size: int) -> dict:
    if size < 32:
        return {}
    export_key, class_key, parent, _, _, field_count, table_count, _ = \
        struct.unpack_from("<8I", vlt, offset)
    if class_key != GAMEPLAY_CLASS or field_count > 1024 or table_count > 256:
        return {}
    if 32 + 4 * table_count + 12 * field_count > size:
        raise ValueError("gameplay.bin gameplay record outside export")
    fields = {"_key": export_key, "_parent": parent}
    for index in range(field_count):
        field_offset = offset + 32 + 4 * table_count + 12 * index
        field, value, flags = struct.unpack_from("<3I", vlt, field_offset)
        name = FIELD_NAMES.get(field)
        if name is None:
            continue
        flags >>= 16
        if flags & 2:
            if value + 8 > len(raw):
                raise ValueError("gameplay.bin array header outside raw block")
            capacity, count, item_size, reserved = struct.unpack_from(
                "<4H", raw, value)
            if (count > capacity or capacity > 4096 or item_size == 0 or
                    value + 8 + capacity * item_size > len(raw)):
                raise ValueError("gameplay.bin array bounds")
            values = []
            for item in range(count):
                item_offset = value + 8 + item * item_size
                item_value = struct.unpack_from("<I", raw, item_offset)[0]
                if name == "Barriers":
                    item_value = _cstring(raw, item_value)
                    if item_value is None:
                        raise ValueError("gameplay.bin barrier string pointer")
                values.append(item_value)
            fields[name] = values
            continue
        # Text values always point to the relocated raw string block. Scalar
        # values marked inline (0x20) live at the field payload in the VLT.
        if name in TEXT_FIELDS:
            decoded = _cstring(raw, value)
            if decoded is not None:
                fields[name] = decoded
            continue
        payload = vlt if flags & 0x20 else raw
        payload_offset = field_offset + 4 if flags & 0x20 else value
        if name in FLOAT_FIELDS:
            fields[name] = struct.unpack_from("<f", payload, payload_offset)[0]
        elif name in BOOL_FIELDS:
            fields[name] = bool(payload[payload_offset])
        else:
            fields[name] = struct.unpack_from("<I", payload, payload_offset)[0]
    return fields


def read_gameplay_records(path: Path) -> dict[int, dict]:
    """Read only gameplay exports needed by the event converter.

    Relocations and arrays are validated before values are exposed. The
    original VPAK remains an input-only file; this function returns scalar
    metadata and bounded references, never raw vault bytes.
    """
    data = path.read_bytes()
    if len(data) < 16:
        raise ValueError("gameplay.bin VPAK header is truncated")
    magic, count, string_offset, string_size = struct.unpack_from("<4I", data)
    if (magic != 0x4B415056 or count > 1024 or
            string_offset + string_size > len(data) or
            16 + count * 20 > len(data)):
        raise ValueError("gameplay.bin VPAK header is invalid")
    records: dict[int, dict] = {}
    for entry in range(count):
        name_offset, raw_size, vlt_size, raw_offset, vlt_offset = \
            struct.unpack_from("<5I", data, 16 + entry * 20)
        if (name_offset >= string_size or raw_offset + raw_size > len(data) or
                vlt_offset + vlt_size > len(data)):
            raise ValueError("gameplay.bin VPAK entry is outside the file")
        raw = bytearray(data[raw_offset:raw_offset + raw_size])
        vlt = bytearray(data[vlt_offset:vlt_offset + vlt_size])
        exports: list[tuple[int, int, int]] = []
        for tag, start, finish in _vpak_chunks(vlt):
            if tag == 0x5074724E:  # PtnR relocation table
                target = raw
                for position in range(start, finish - 11, 12):
                    offset, kind, target_index, destination = \
                        struct.unpack_from("<IHHI", vlt, position)
                    if kind == 0:
                        break
                    if kind == 2:
                        if target_index not in (0, 1):
                            raise ValueError("gameplay.bin relocation target")
                        target = vlt if target_index == 0 else raw
                    elif kind in (1, 3):
                        if offset + 4 > len(target) or destination > len(raw):
                            raise ValueError("gameplay.bin relocation bounds")
                        struct.pack_into("<I", target, offset, destination)
                    else:
                        raise ValueError("gameplay.bin relocation kind")
            elif tag == 0x4578704E:  # ExpN export table
                if start + 4 > finish:
                    raise ValueError("gameplay.bin export header")
                export_count = struct.unpack_from("<I", vlt, start)[0]
                if export_count > 4096 or start + 4 + export_count * 20 > finish:
                    raise ValueError("gameplay.bin export bounds")
                for position in range(start + 4,
                                      start + 4 + export_count * 20, 20):
                    key, export_type, reserved, export_size, export_offset = \
                        struct.unpack_from("<5I", vlt, position)
                    if reserved or export_offset + export_size > len(vlt):
                        raise ValueError("gameplay.bin export payload")
                    if export_type == 0x8E112EB7:
                        exports.append((key, export_offset, export_size))
        for key, export_offset, export_size in exports:
            fields = _decode_gameplay_fields(raw, vlt, export_offset,
                                              export_size)
            if fields:
                fields["_vault"] = entry
                # References in GCollectionKey arrays use the payload key,
                # not the ExpN table key.
                payload_key = fields.pop("_key", key)
                previous = records.get(payload_key)
                if previous is None:
                    records[payload_key] = fields
                else:
                    # The same logical key can have a sparse override in a
                    # later vault. Merge only missing values so a concrete
                    # preset is not erased by a variant record.
                    for name, value in fields.items():
                        if name not in previous or previous[name] in ("", [], None):
                            previous[name] = value
    return records


def source_metadata(data: bytes, event_id: str,
                    records: dict[int, dict] | None = None) -> dict:
    """Extract verified event metadata without copying gameplay records."""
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
    direct: dict = {}
    if records is not None:
        source = next((fields for fields in records.values()
                       if fields.get("EventID") == event_id), None)
        if source is not None:
            # Keep only fields that have a portable runtime representation.
            for name in (
                    "Name", "gameplayvault", "NumLaps", "DifficultyLevel",
                    "SkillLevel", "MinimumAIPerformance",
                    "CatchUpDerivative", "CatchUpIntegral", "RivalBestTime",
                    "StartPercent", "StartTime", "InitialPlayerSpeed",
                    "DoCountdown", "RollingStart", "PostRaceActivity",
                    "RestartActivity", "racestart", "racefinish"):
                if name in source:
                    direct[name] = source[name]
            presets = []
            opponent_records = []
            opponent_profiles = []
            for opponent_key in source.get("Opponents", []):
                opponent = records.get(opponent_key, {})
                opponent_records.append(opponent)
                preset = opponent.get("PresetRide")
                if preset and preset not in presets and len(presets) < 8:
                    presets.append(preset)
                if len(opponent_profiles) < 8:
                    opponent_profiles.append({
                        "preset": preset or "",
                        "skill_level": opponent.get("SkillLevel", -1),
                        "min_ai_performance": opponent.get(
                            "MinimumAIPerformance", 0.0),
                        "catchup_derivative": opponent.get(
                            "CatchUpDerivative", 0.0),
                        "catchup_integral": opponent.get(
                            "CatchUpIntegral", 0.0),
                    })
            if presets:
                direct["opponent_presets"] = presets
            if opponent_profiles:
                direct["opponent_profiles"] = opponent_profiles
            if opponent_records:
                # The first opponent is the career rival for the six-event
                # catalog. Preserve its source tuning separately from the
                # event-level difficulty so runtime consumers can evolve to
                # multi-opponent grids without changing NFE1.
                rival = opponent_records[0]
                for name, output_name in (
                        ("SkillLevel", "opponent_skill_level"),
                        ("MinimumAIPerformance", "opponent_min_ai_performance")):
                    if name in rival:
                        direct[output_name] = rival[name]
            if source.get("Barriers"):
                # Direct VPAK references carry the active marker, including
                # the leading '*' used by the original data.
                direct["barriers"] = []
                for barrier in source["Barriers"][:32]:
                    match = BARRIER_RE.match(barrier)
                    if match is not None:
                        direct["barriers"].append({
                            "spline_id": int(match.group(1)),
                            "active": not barrier.startswith("*"),
                        })
    result = {
        "source_offset": offset,
        "source_profile": profile,
        "source_mode": mode,
        "barriers": barriers,
        "metadata_verified": bool(profile or mode),
    }
    result.update(direct)
    if direct:
        result["metadata_verified"] = True
    return result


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
          routes_root: Path | None = None,
          barrier_map: Path | None = None) -> dict:
    gameplay = game / "GLOBAL" / "gameplay.bin"
    raw = gameplay.read_bytes()
    missing = [event[0] for event in EVENTS if event[0].encode("ascii") not in raw]
    if missing:
        raise ValueError(f"gameplay.bin lacks event ids: {', '.join(missing)}")

    records = read_gameplay_records(gameplay)
    metadata = {
        event[0]: source_metadata(raw, event[0], records) for event in EVENTS
    }
    rows = [list(event) for event in EVENTS]
    for row in rows:
        source = metadata[row[0]]
        # Carry the authored lap count into the portable NFE1 descriptor.
        # Older records default to the one-lap value from EVENTS while the
        # generated catalog remains bounded for the Vita runtime.
        try:
            authored_laps = int(source.get("NumLaps", row[4]))
        except (TypeError, ValueError):
            authored_laps = row[4]
        row[4] = max(1, min(8, authored_laps))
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

    barrier_maps: dict = {}
    if barrier_map is not None:
        loaded_map = json.loads(barrier_map.read_text(encoding="utf-8"))
        if not isinstance(loaded_map, dict):
            raise ValueError("barrier map must be an event-to-spline object")
        barrier_maps = loaded_map.get("events", loaded_map)
        if not isinstance(barrier_maps, dict):
            raise ValueError("barrier map must be an event-to-spline object")
    # Keep event-specific spline references in an optional sidecar. NFB1/v2
    # can carry route fractions from a separate world-instance converter;
    # without that input the runtime retains its bounded deterministic fallback.
    barrier_output = output.with_name("events.nfb")
    with barrier_output.open("wb") as stream:
        barrier_version = 2 if barrier_map is not None else 1
        stream.write(struct.pack("<4sII", b"NFB1", barrier_version, len(rows)))
        for event_id, *_ in rows:
            barriers = metadata[event_id]["barriers"][:32]
            stream.write(fixed(event_id, 16))
            stream.write(struct.pack("<B3x", len(barriers)))
            ids = [item["spline_id"] for item in barriers]
            active = [1 if item["active"] else 0 for item in barriers]
            stream.write(struct.pack("<32I", *(ids + [0] * (32 - len(ids)))))
            stream.write(bytes(active + [0] * (32 - len(active))))
            if barrier_version == 2:
                fractions = [0.0] * 32
                mapped = [0] * 32
                event_map = barrier_maps.get(event_id, {})
                if not isinstance(event_map, dict):
                    raise ValueError(f"barrier map for {event_id} must be an object")
                for index, item in enumerate(barriers):
                    value = event_map.get(str(item["spline_id"]))
                    if value is None:
                        value = event_map.get(item["spline_id"])
                    try:
                        fraction = float(value)
                    except (TypeError, ValueError):
                        continue
                    if 0.0 <= fraction <= 1.0:
                        fractions[index] = fraction
                        mapped[index] = 1
                stream.write(struct.pack("<32f", *fractions))
                stream.write(bytes(mapped))

    # Keep the original rival/preset fields in a separate, optional sidecar.
    # NFE1 remains byte-for-byte compatible with older packs while the Vita
    # runtime can opt into exact source tuning when this file is present.
    profile_output = output.with_name("events.nfp")
    with profile_output.open("wb") as stream:
        # Version 3 keeps the legacy scalar tuning and adds bounded per-rival
        # source tuning. Runtime readers still accept NFP1 versions 1 and 2.
        stream.write(struct.pack("<4sII", b"NFP1", 3, len(rows)))
        for event_id, *_ in rows:
            source = metadata[event_id]
            presets = source.get("opponent_presets", [])[:8]
            profiles = source.get("opponent_profiles", [])[:8]
            stream.write(fixed(event_id, 16))
            stream.write(struct.pack("<I", len(profiles)))
            for profile in profiles:
                stream.write(fixed(profile.get("preset", ""), 24))
                stream.write(struct.pack(
                    "<i3f",
                    int(profile.get("skill_level", -1)),
                    float(profile.get("min_ai_performance", 0.0)),
                    float(profile.get("catchup_derivative", 0.0)),
                    float(profile.get("catchup_integral", 0.0)),
                ))
            for _ in range(8 - len(profiles)):
                stream.write(bytes(40))
            # Keep the v2-compatible event scalar block after the per-rival
            # array. This lets the reader preserve event difficulty and start
            # metadata while each grid entry receives its authored values.
            stream.write(struct.pack(
                "<ii5fI",
                int(source.get("DifficultyLevel", -1)),
                int(source.get("opponent_skill_level", -1)),
                float(source.get("opponent_min_ai_performance", 0.0)),
                float(source.get("CatchUpDerivative", 0.0)),
                float(source.get("CatchUpIntegral", 0.0)),
                float(source.get("RivalBestTime", 0.0)),
                float(source.get("InitialPlayerSpeed", 0.0)),
                (1 if source.get("DoCountdown") else 0) |
                (2 if source.get("RollingStart") else 0),
            ))

    report = {
        "schema": "nfsmw-original-event-catalog/v1",
        "source": str(gameplay),
        "source_sha256": hashlib.sha256(raw).hexdigest(),
        "profile_sidecar": str(profile_output),
        "profile_format": "NFP1/v3",
        "profile_preset_capacity": 8,
        "profile_tuning_capacity": 8,
        "barrier_sidecar_format": "NFB1/v2" if barrier_map is not None
        else "NFB1/v1",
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
            "barrier spline identifiers are verified; unmapped entries retain a deterministic route fallback",
            "opponent presets are decoded into optional events.nfp; story media still requires a separate bounded converter",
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
    parser.add_argument("--barrier-map", type=Path,
                        help="optional JSON event/spline-to-route-fraction map")
    args = parser.parse_args()
    report = build(args.game, args.output, args.traffic_graph, args.routes_root,
                   args.barrier_map)
    print(json.dumps({"events": len(report["events"]), "output": str(args.output)}))


if __name__ == "__main__":
    main()
