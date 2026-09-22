#!/usr/bin/env python3
"""Convert the installed STREAML2RA world to the port's NFWI/NFWT tiles.

The converter is deliberately host-only and dependency-free.  It reads the
user's original BUN through mmap, keeps geometry as bounded source ranges, and
stores only transformed tile triangles in NFSMW_PORT_WORK_ROOT.  It does not
copy source assets into the repository and it does not use the generated
world.json/texture-map.json files from the reference port.
"""

from __future__ import annotations

import argparse
import json
import math
import mmap
import os
import struct
import sys
from collections import defaultdict
from dataclasses import dataclass
from pathlib import Path
from typing import Iterable, Iterator, Sequence


WORLD_ROOT = 0x80134000
WORLD_META = 0x80134001
GROUP = 0x80134010
SCENERY = 0x80034100
GEOMETRY = 0x80134100
OBJECT = 0x00134011
TEXTURES = 0x00134012
DESCRIPTOR = 0x00134B02
VERTEX_BUFFER = 0x00134B01
INDEX_BUFFER = 0x00134B03
MATERIAL = 0x00134C02
SCENERY_INFO = 0x00034102
SCENERY_INSTANCES = 0x00034103

CELL = 128.0
CELL_INT = 128
MAX_WORLD_TRIANGLES = 150_000
MAX_ROAD_TRIANGLES = 80_000
MAX_PACK_BYTES = 512 * 1024 * 1024
TRIANGLE_STRUCT = struct.Struct("<9fI")
ROOT_MAGIC = struct.pack("<I", WORLD_ROOT)
SCENERY_MAGIC = struct.pack("<I", SCENERY)


def u32(data: mmap.mmap, offset: int) -> int:
    return struct.unpack_from("<I", data, offset)[0]


def i16(data: mmap.mmap, offset: int) -> int:
    return struct.unpack_from("<h", data, offset)[0]


def f32(data: mmap.mmap, offset: int) -> float:
    return struct.unpack_from("<f", data, offset)[0]


def aligned(offset: int, alignment: int) -> int:
    return (offset + alignment - 1) & ~(alignment - 1)


def chunks(data: mmap.mmap, begin: int, end: int) -> Iterator[tuple[int, int, int]]:
    """Yield (tag, payload, end) while refusing malformed chunk boundaries."""
    cursor = begin
    while cursor < end:
        if cursor + 8 > end:
            raise ValueError(f"short chunk at 0x{cursor:x}")
        tag, size = struct.unpack_from("<II", data, cursor)
        payload = cursor + 8
        chunk_end = payload + size
        if chunk_end > end:
            raise ValueError(
                f"chunk overflow at 0x{cursor:x}: 0x{size:x} > 0x{end:x}"
            )
        yield tag, payload, chunk_end
        cursor = chunk_end


def padding_11(data: mmap.mmap, begin: int, end: int) -> int:
    cursor = begin
    while cursor + 4 <= end and data[cursor : cursor + 4] == b"\x11" * 4:
        cursor += 4
    return cursor


def printable_run(data: mmap.mmap, begin: int, end: int) -> str:
    cursor = begin
    while cursor < end and 0x20 <= data[cursor] <= 0x7E:
        cursor += 1
    return bytes(data[begin:cursor]).decode("ascii", "ignore")


def first_printable_run(data: mmap.mmap, begin: int, end: int,
                        minimum: int = 4) -> str:
    for cursor in range(begin, end):
        if not 0x20 <= data[cursor] <= 0x7E:
            continue
        candidate = printable_run(data, cursor, end)
        if len(candidate) >= minimum:
            return candidate
    return ""


OBJECT_MARKERS = (
    "OBJ_",
    "ARC_",
    "WAL_",
    "TRN",
    "XW_",
    "ORG_",
    "SKY",
    "ROAD",
    "FENCE",
    "BARRIER",
    "LIGHT",
    "FX_",
)


def object_name(data: mmap.mmap, begin: int, end: int) -> str:
    limit = min(end, begin + 0x120)
    for cursor in range(begin, max(begin, limit - 8)):
        if not 0x20 <= data[cursor] <= 0x7E:
            continue
        run = printable_run(data, cursor, limit)
        if len(run) < 8:
            continue
        for marker in OBJECT_MARKERS:
            at = run.find(marker)
            if at >= 0 and len(run) - at >= 8:
                return run[at:].split("\x00", 1)[0]
    return ""


@dataclass(frozen=True)
class Descriptor:
    stream: int
    vertices: int
    triangles: int
    index_offset: int
    index_count: int
    texture_index: int


@dataclass(frozen=True)
class VertexStream:
    offset: int
    bytes: int
    stride: int


@dataclass(frozen=True)
class Mesh:
    key: int
    name: str
    descriptors: tuple[Descriptor, ...]
    streams: tuple[VertexStream, ...]
    index_offset: int
    index_bytes: int
    material_names: tuple[str, ...]


@dataclass(frozen=True)
class Instance:
    key: int
    lod_keys: tuple[int, int, int, int]
    name: str
    position: tuple[float, float, float]
    rotation: tuple[float, ...]


def descriptor_base(data: mmap.mmap, payload: int, end: int) -> int | None:
    cursor = padding_11(data, payload, end)
    if (end - cursor) % 0x68 == 0:
        return cursor
    standalone = aligned(payload, 16)
    if standalone <= end and (end - standalone) % 0x68 == 0:
        return standalone
    return None


def parse_mesh(data: mmap.mmap, group_payload: int, group_end: int,
               key: int, name: str) -> Mesh | None:
    descriptors: list[Descriptor] = []
    material_names: list[str] = []
    stream_ranges: list[tuple[int, int]] = []
    index_offset = 0
    index_bytes = 0
    last_effect: int | None = None
    stream = 0

    for tag, payload, end in chunks(data, group_payload, group_end):
        if tag != GEOMETRY:
            continue
        for mesh_tag, mesh_payload, mesh_end in chunks(data, payload, end):
            if mesh_tag == DESCRIPTOR:
                base = descriptor_base(data, mesh_payload, mesh_end)
                if base is None:
                    continue
                for cursor in range(base, mesh_end, 0x68):
                    effect = u32(data, cursor + 48)
                    if last_effect is not None and effect != last_effect:
                        stream += 1
                    last_effect = effect
                    vertices = u32(data, cursor + 60)
                    triangles = u32(data, cursor + 64)
                    index_count = u32(data, cursor + 0x5C)
                    if not vertices or not triangles or index_count != triangles * 3:
                        continue
                    descriptors.append(
                        Descriptor(
                            stream=stream,
                            vertices=vertices,
                            triangles=triangles,
                            index_offset=u32(data, cursor + 0x44),
                            index_count=index_count,
                            texture_index=u32(data, cursor + 24),
                        )
                    )
            elif mesh_tag == VERTEX_BUFFER:
                begin = padding_11(data, mesh_payload, mesh_end)
                stream_ranges.append((begin, mesh_end))
            elif mesh_tag == INDEX_BUFFER:
                begin = padding_11(data, mesh_payload, mesh_end)
                if (mesh_end - begin) % 2 == 0:
                    index_offset = begin
                    index_bytes = mesh_end - begin
            elif mesh_tag == MATERIAL:
                candidate = first_printable_run(data, mesh_payload, mesh_end)
                if candidate and candidate not in material_names:
                    material_names.append(candidate[:24])

    if not descriptors or not stream_ranges or not index_bytes:
        return None

    counts = [0] * len(stream_ranges)
    for descriptor in descriptors:
        if descriptor.stream >= len(counts):
            return None
        counts[descriptor.stream] += descriptor.vertices

    streams: list[VertexStream] = []
    for (begin, end), count in zip(stream_ranges, counts):
        if count == 0 or end - begin <= 0 or (end - begin) % count:
            streams.append(VertexStream(begin, end - begin, 0))
            continue
        byte_count = end - begin
        stride = byte_count // count
        if stride not in (24, 36, 44, 60, 32, 40, 48, 64):
            stride = 0
        streams.append(VertexStream(begin, byte_count, stride))

    if any(descriptor.stream >= len(streams) or not streams[descriptor.stream].stride
           for descriptor in descriptors):
        return None
    return Mesh(key, name, tuple(descriptors), tuple(streams), index_offset,
                index_bytes, tuple(material_names))


def parse_group(data: mmap.mmap, payload: int, end: int) -> Mesh | None:
    key = 0
    name = ""
    for tag, chunk_payload, chunk_end in chunks(data, payload, end):
        if tag != OBJECT:
            continue
        header = chunk_payload
        if chunk_payload + 16 > chunk_end or u32(data, chunk_payload + 12) != 0x16:
            header = aligned(chunk_payload, 16)
        if header + 20 > chunk_end:
            return None
        key = u32(data, header + 16)
        name = object_name(data, header + 120, min(chunk_end, header + 224))
        break
    if not key:
        return None
    return parse_mesh(data, payload, end, key, name)


def walk_objects(data: mmap.mmap, begin: int, end: int,
                 output: dict[int, Mesh], depth: int = 0) -> None:
    if depth > 32:
        return
    try:
        local_chunks = list(chunks(data, begin, end))
    except ValueError:
        return
    for tag, payload, chunk_end in local_chunks:
        if tag == GROUP:
            mesh = parse_group(data, payload, chunk_end)
            if mesh is not None:
                output.setdefault(mesh.key, mesh)
        elif tag in (WORLD_ROOT, WORLD_META):
            walk_objects(data, payload, chunk_end, output, depth + 1)


def valid_root(data: mmap.mmap, offset: int) -> int | None:
    if offset + 0x1C > len(data) or u32(data, offset) != WORLD_ROOT:
        return None
    size = u32(data, offset + 4)
    if size < 0x20 or offset + 8 + size > len(data):
        return None
    if u32(data, offset + 0x14) == WORLD_META:
        metadata_start = offset + 0x1C
        metadata_size = u32(data, offset + 0x18)
    elif u32(data, offset + 0x18) == WORLD_META:
        # Stream roots from the later PC build carry an extra zero field and
        # start the world-meta chunk at +0x20 instead of +0x1c.
        metadata_start = offset + 0x20
        metadata_size = u32(data, offset + 0x1C)
    else:
        return None
    metadata_end = metadata_start + metadata_size
    if metadata_size >= size or metadata_end > offset + 8 + size:
        return None
    if u32(data, metadata_start) != 0x00134002 or \
            u32(data, metadata_end - 8) != 0x80134008:
        return None
    return size


def root_body(data: mmap.mmap, offset: int) -> int | None:
    if u32(data, offset + 0x14) == WORLD_META:
        return offset + 0x1C + u32(data, offset + 0x18) - 8
    if u32(data, offset + 0x18) == WORLD_META:
        return offset + 0x20 + u32(data, offset + 0x1C) - 8
    return None


def find_roots(data: mmap.mmap) -> Iterator[tuple[int, int]]:
    cursor = data.find(ROOT_MAGIC)
    while cursor >= 0:
        size = valid_root(data, cursor)
        if size is not None:
            yield cursor, size
        cursor = data.find(ROOT_MAGIC, cursor + 4)


def parse_scenery(data: mmap.mmap, offset: int) -> list[Instance]:
    if offset + 8 > len(data) or u32(data, offset) != SCENERY:
        return []
    end = offset + 8 + u32(data, offset + 4)
    if end > len(data):
        return []
    infos: list[tuple[str, tuple[int, int, int, int]]] = []
    records: list[tuple[tuple[float, float, float], tuple[float, ...], int]] = []
    section = 0
    try:
        children = list(chunks(data, offset + 8, end))
    except ValueError:
        return []
    for tag, payload, child_end in children:
        if tag == 0x34101 and payload + 16 <= child_end:
            section = struct.unpack_from("<i", data, payload + 12)[0]
        elif tag == SCENERY_INFO and (child_end - payload) % 72 == 0:
            infos = []
            for cursor in range(payload, child_end, 72):
                raw_name = bytes(data[cursor : cursor + 24]).split(b"\0", 1)[0]
                name = raw_name.decode("ascii", "ignore")
                keys = struct.unpack_from("<4I", data, cursor + 24)
                infos.append((name, keys))
        elif tag == SCENERY_INSTANCES:
            begin = aligned(payload, 16)
            if begin <= child_end and (child_end - begin) % 64 == 0:
                for cursor in range(begin, child_end, 64):
                    position = struct.unpack_from("<3f", data, cursor + 32)
                    rotation = tuple(v / 8192.0 for v in struct.unpack_from(
                        "<9h", data, cursor + 44))
                    info = struct.unpack_from("<h", data, cursor + 62)[0]
                    records.append((position, rotation, info))
    output: list[Instance] = []
    for position, rotation, info in records:
        if info < 0 or info >= len(infos):
            continue
        name, keys = infos[info]
        # Preserve the primary key here. LOD resolution happens after all
        # roots have been indexed, so the converter can choose a fallback.
        output.append(Instance(keys[0], keys, name, position, rotation))
    return output


def find_scenery(data: mmap.mmap) -> Iterator[int]:
    cursor = data.find(SCENERY_MAGIC)
    while cursor >= 0:
        size = u32(data, cursor + 4) if cursor + 8 <= len(data) else 0
        if 16 <= size <= 16 * 1024 * 1024 and cursor + 8 + size <= len(data):
            yield cursor
        cursor = data.find(SCENERY_MAGIC, cursor + 4)


def resolve_instances(data: mmap.mmap, meshes: dict[int, Mesh]) -> tuple[list[Instance], dict]:
    instances: list[Instance] = []
    sections = 0
    duplicates = 0
    seen_sections: set[int] = set()
    unresolved = 0
    lod_fallbacks = 0
    raw_instances = 0
    for offset in find_scenery(data):
        if offset in seen_sections:
            continue
        seen_sections.add(offset)
        section = parse_scenery(data, offset)
        if not section:
            continue
        sections += 1
        raw_instances += len(section)
        for item in section:
            selected = next((candidate for candidate in item.lod_keys
                             if candidate in meshes), None)
            if selected is None:
                unresolved += 1
                continue
            if selected != item.key:
                lod_fallbacks += 1
            instances.append(item if selected == item.key else Instance(
                selected, item.lod_keys, item.name, item.position, item.rotation))
    return instances, {"sections": sections, "duplicates": duplicates,
                       "raw_instances": raw_instances,
                       "unresolved": unresolved, "lod_fallbacks": lod_fallbacks}


def transform_vertex(data: mmap.mmap, stream: VertexStream, index: int,
                     matrix: Sequence[float], position: Sequence[float],
                     origin: Sequence[float]) -> tuple[float, float, float] | None:
    if index < 0 or index * stream.stride + 12 > stream.bytes:
        return None
    cursor = stream.offset + index * stream.stride
    source = struct.unpack_from("<3f", data, cursor)
    if not all(math.isfinite(value) and abs(value) < 100000 for value in source):
        return None
    x = source[0] * matrix[0] + source[1] * matrix[3] + source[2] * matrix[6]
    y = source[0] * matrix[1] + source[1] * matrix[4] + source[2] * matrix[7]
    z = source[0] * matrix[2] + source[1] * matrix[5] + source[2] * matrix[8]
    result = (x + position[0] - origin[0], y + position[1] - origin[1],
              z + position[2] - origin[2])
    if not all(math.isfinite(value) and abs(value) < 32768 for value in result):
        return None
    return result


def color_for(name: str, road: bool) -> int:
    upper = name.upper()
    if road or "ROAD" in upper or upper.startswith("TRN"):
        return 0xFF5C5C58
    if any(word in upper for word in ("TREE", "GRASS", "BUSH", "ORGANIC")):
        return 0xFF637A3D
    if any(word in upper for word in ("WATER", "OCEAN", "RIVER")):
        return 0xFF426B8F
    return 0xFF9A927E


def append_triangle(tiles: dict[tuple[int, int], list[bytearray]],
                    vertices: Sequence[tuple[float, float, float]],
                    color: int, road: bool, counters: dict) -> None:
    minimum_x = math.floor(min(v[0] for v in vertices) / CELL)
    maximum_x = math.floor(max(v[0] for v in vertices) / CELL)
    minimum_y = math.floor(min(v[1] for v in vertices) / CELL)
    maximum_y = math.floor(max(v[1] for v in vertices) / CELL)
    if maximum_x - minimum_x > 64 or maximum_y - minimum_y > 64:
        counters["oversized_triangles"] += 1
        return
    wire = TRIANGLE_STRUCT.pack(*(value for vertex in vertices for value in vertex), color)
    for tile_x in range(minimum_x, maximum_x + 1):
        for tile_y in range(minimum_y, maximum_y + 1):
            tile = tiles.setdefault((tile_x, tile_y), [bytearray(), bytearray()])
            # Roads remain visible in the world stream and are duplicated in
            # the dedicated ground-support stream for cheap physics queries.
            tile[0].extend(wire)
            if road:
                tile[1].extend(wire)


def export(game_root: Path, output: Path, max_instances: int | None) -> dict:
    source = game_root / "TRACKS" / "STREAML2RA.BUN"
    if not source.is_file():
        raise FileNotFoundError(source)
    output.mkdir(parents=True, exist_ok=True)
    with source.open("rb") as source_file, mmap.mmap(source_file.fileno(), 0,
                                                     access=mmap.ACCESS_READ) as data:
        meshes: dict[int, Mesh] = {}
        roots = 0
        for offset, size in find_roots(data):
            roots += 1
            body = root_body(data, offset)
            end = offset + 8 + size
            if body is not None and body < end:
                walk_objects(data, body, end, meshes)
        instances, scenery_report = resolve_instances(data, meshes)
        unresolved = scenery_report["unresolved"]
        resolved = [item for item in instances if item.key in meshes]
        if max_instances is not None:
            resolved = resolved[:max_instances]
        if not resolved:
            raise RuntimeError("no scenery instance could be resolved to a mesh")

        minimum = [float("inf")] * 3
        maximum = [float("-inf")] * 3
        for item in resolved:
            for axis, value in enumerate(item.position):
                minimum[axis] = min(minimum[axis], value)
                maximum[axis] = max(maximum[axis], value)
        origin = tuple((minimum[axis] + maximum[axis]) * 0.5 for axis in range(3))

        grouped: dict[int, list[Instance]] = defaultdict(list)
        signatures: set[tuple] = set()
        duplicates = 0
        for item in resolved:
            signature = (item.key, *item.position, *item.rotation)
            if signature in signatures:
                duplicates += 1
                continue
            signatures.add(signature)
            grouped[item.key].append(item)

        tiles: dict[tuple[int, int], list[bytearray]] = {}
        counters = {
            "instances": 0,
            "triangles": 0,
            "degenerate_triangles": 0,
            "invalid_vertices": 0,
            "oversized_triangles": 0,
            "unresolved_instances": unresolved,
            "templates": 0,
            "road_triangles": 0,
        }
        for key, item_group in grouped.items():
            mesh = meshes[key]
            counters["templates"] += 1
            upper = mesh.name.upper()
            if upper.startswith("SHD") or upper.startswith("SHADOW") or \
                    "TRACKBARRIERPLAYER" in upper or upper.startswith("SKY"):
                continue
            road = upper.startswith("TRN") and not any(
                word in upper for word in ("WATER", "OCEAN", "SKY")
            )
            color = color_for(mesh.name, road)
            for item in item_group:
                counters["instances"] += 1
                for descriptor in mesh.descriptors:
                    stream = mesh.streams[descriptor.stream]
                    matrix = item.rotation
                    for triangle_index in range(descriptor.triangles):
                        base = descriptor.index_offset + triangle_index * 3
                        indices = []
                        valid = True
                        for index_index in range(3):
                            at = mesh.index_offset + (base + index_index) * 2
                            if at + 2 > mesh.index_offset + mesh.index_bytes:
                                valid = False
                                break
                            indices.append(struct.unpack_from("<H", data, at)[0])
                        if not valid:
                            counters["invalid_vertices"] += 1
                            continue
                        vertices = []
                        for index in indices:
                            vertex = transform_vertex(data, stream, index, matrix,
                                                      item.position, origin)
                            if vertex is None:
                                valid = False
                                break
                            vertices.append(vertex)
                        if not valid:
                            counters["invalid_vertices"] += 1
                            continue
                        a, b, c = vertices
                        ab = (b[0] - a[0], b[1] - a[1], b[2] - a[2])
                        ac = (c[0] - a[0], c[1] - a[1], c[2] - a[2])
                        cross = (ab[1] * ac[2] - ab[2] * ac[1],
                                 ab[2] * ac[0] - ab[0] * ac[2],
                                 ab[0] * ac[1] - ab[1] * ac[0])
                        if sum(value * value for value in cross) <= 1e-8:
                            counters["degenerate_triangles"] += 1
                            continue
                        append_triangle(tiles, vertices, color, road, counters)
                        counters["triangles"] += 1
                        if road:
                            counters["road_triangles"] += 1

        table: list[tuple[int, int, int, int, int]] = []
        pack_offset = 0
        pack_path = output / "world.nfp"
        with pack_path.open("wb") as pack:
            for (tile_x, tile_y), (world, road) in sorted(tiles.items()):
                world_count = len(world) // TRIANGLE_STRUCT.size
                road_count = len(road) // TRIANGLE_STRUCT.size
                if world_count > MAX_WORLD_TRIANGLES or road_count > MAX_ROAD_TRIANGLES:
                    raise RuntimeError(
                        f"tile budget exceeded ({tile_x},{tile_y}): "
                        f"{world_count}/{road_count}"
                    )
                if world_count == 0 and road_count == 0:
                    continue
                record = struct.pack("<4sIII", b"NFWT", 1, world_count, road_count)
                table.append((tile_x, tile_y, world_count, road_count, pack_offset))
                pack.write(record)
                pack.write(world)
                pack.write(road)
                pack_offset += len(record) + len(world) + len(road)
                if pack_offset > MAX_PACK_BYTES:
                    raise RuntimeError("world pack exceeds 512 MiB budget")
        if not table:
            raise RuntimeError("no non-empty world tile was produced")
        with (output / "world.nfi").open("wb") as index:
            index.write(struct.pack("<4sIII", b"NFWI", 2, CELL_INT, len(table)))
            for row in table:
                index.write(struct.pack("<iiIII", *row))

        # Keep the material boundary independent from the geometry pack.  The
        # first pack uses diagnostic colors, but this manifest preserves the
        # descriptor texture indices and object names needed to attach TPK
        # textures later without re-reading or rewriting world.nfp.
        material_records = []
        for mesh in sorted(meshes.values(), key=lambda candidate: candidate.key):
            texture_indices = sorted({descriptor.texture_index
                                      for descriptor in mesh.descriptors
                                      if descriptor.texture_index < 0x10000})
            material_records.append({
                "key": mesh.key,
                "name": mesh.name,
                "texture_indices": texture_indices,
                "material_names": list(mesh.material_names),
                "descriptors": len(mesh.descriptors),
            })
        material_manifest = output / "world-materials.json"
        material_manifest.write_text(json.dumps({
            "schema": "nfsmw-original-world-materials/v1",
            "source": str(source),
            "records": material_records,
            "limitations": [
                "texture indices still require a TPK name/hash resolver",
                "world.nfp version 1 continues to use diagnostic colors",
            ],
        }, indent=2), encoding="utf-8")

        report = {
            "schema": "nfsmw-original-world-export/v1",
            "source": str(source),
            "output": str(output),
            "roots": roots,
            "templates": len(meshes),
            "scenery_sections": scenery_report["sections"],
            "instances_seen": scenery_report["raw_instances"],
            "instances_available": len(instances),
            "instances_resolved": len(resolved),
            "instances_deduplicated": len(signatures),
            "duplicates_removed": duplicates,
            "origin": origin,
            "cell_metres": CELL_INT,
            "tiles": len(table),
            "pack_bytes": pack_offset,
            "material_manifest": str(material_manifest),
            "material_records": len(material_records),
            "meshes_available": len(meshes),
            **counters,
            "lod_fallbacks": scenery_report["lod_fallbacks"],
            "textured": False,
            "limitations": [
                "diffuse materials use diagnostic colors in version 1",
                "collision and dynamic event geometry are not exported",
                "source coordinates use a derived bounding-box origin",
            ],
        }
        (output / "world-export.json").write_text(
            json.dumps(report, indent=2), encoding="utf-8"
        )
        return report


def main(argv: Sequence[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game_root", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--max-instances", type=int, default=None,
                        help="limit resolved instances for a fast smoke pack")
    args = parser.parse_args(argv)
    try:
        report = export(args.game_root, args.output, args.max_instances)
    except (OSError, ValueError, RuntimeError, struct.error) as error:
        print(f"original_world_export: {error}", file=sys.stderr)
        return 1
    print(json.dumps(report, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
