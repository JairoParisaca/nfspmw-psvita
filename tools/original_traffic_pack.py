#!/usr/bin/env python3
"""Build bounded textured traffic models from the original PC installation.

The generated data is disposable and belongs under ``NFSMW_PORT_WORK_ROOT``.
The source repository stores only this reader/converter; it never stores game
assets.  The mesh format is deliberately small: NFCT triangles plus a raw
RGBA atlas that the Vita renderer can upload without Pillow or a desktop
image dependency.

NFCT v1 records are ``<15fI``: three positions, three UV pairs and an RGBA
vertex color.  NFAW v1 keeps wheel pivots/radius for the next vehicle physics
pass.  The runtime may render a bounded prefix of the triangles while the
whole pack remains available for a future GPU path.
"""

from __future__ import annotations

import argparse
import json
import math
import struct
import sys
from pathlib import Path

# Reuse the repository's stdlib-only TPK/JDLZ/HUFF reader.  This keeps all
# compression code in one tested place and avoids installing Pillow.
sys.path.insert(0, str(Path(__file__).resolve().parent))
from original_world_texture_pack import collect_bun, resize_nearest  # noqa: E402

OPPONENT_FALLBACK_COLORS = {
    "MUSTANGGT": (178, 28, 38, 255),
    "SUPRA": (155, 157, 160, 255),
    "SLR": (35, 36, 38, 255),
}

POLICE_FALLBACK_COLORS = {
    "COPMIDSIZE": (24, 42, 92, 255),
}


def chunks(data: bytes, begin: int = 0, end: int | None = None):
    end = len(data) if end is None else end
    cursor = begin
    while cursor < end:
        if cursor + 8 > end:
            raise ValueError("short geometry chunk")
        tag, size = struct.unpack_from("<II", data, cursor)
        payload = cursor + 8
        finish = payload + size
        if finish > end:
            raise ValueError("geometry chunk overflow")
        yield tag, payload, finish
        cursor = finish


def leaves(data: bytes, begin: int, end: int):
    for tag, start, finish in chunks(data, begin, end):
        if tag == 0x80134100:
            yield from leaves(data, start, finish)
        else:
            yield tag, start, finish


def aligned(value: int, alignment: int) -> int:
    return (value + alignment - 1) & ~(alignment - 1)


def parse_solid(data: bytes, begin: int, end: int):
    materials = []
    buffers = []
    index_start = index_end = None
    name = ""
    texture_ids: list[int] = []
    for tag, start, finish in leaves(data, begin, end):
        if tag == 0x134011:
            start = aligned(start, 16)
            if finish - start < 161 or data[start + 12] != 0x16:
                raise ValueError("invalid geometry solid header")
            name = data[start + 160:finish].split(b"\0", 1)[0].decode(
                "ascii", "ignore")
        elif tag == 0x134012:
            texture_ids = [struct.unpack_from("<I", data, p)[0]
                           for p in range(start, finish, 8)]
        elif tag == 0x134B02:
            start = aligned(start, 16)
            if (finish - start) % 104:
                raise ValueError("invalid material table")
            stream = 0
            last_effect = None
            for p in range(start, finish, 104):
                effect = struct.unpack_from("<I", data, p + 48)[0]
                if last_effect is not None and effect != last_effect:
                    stream += 1
                vertex_count, triangle_count = struct.unpack_from(
                    "<II", data, p + 60)
                material_index = data[p + 24]
                materials.append((stream, vertex_count, triangle_count,
                                  material_index))
                last_effect = effect
        elif tag == 0x134B01:
            buffers.append((aligned(start, 128), finish))
        elif tag == 0x134B03:
            index_start = aligned(start, 16)
            index_end = finish
    if not name or index_start is None or index_end is None:
        return None

    counts = [0] * len(buffers)
    for stream, vertex_count, _, _ in materials:
        if stream >= len(counts):
            raise ValueError(f"{name}: vertex stream index")
        counts[stream] += vertex_count
    vertices = []
    uvs = []
    for (start, finish), count in zip(buffers, counts):
        if not count or (finish - start) % count:
            raise ValueError(f"{name}: vertex stride")
        stride = (finish - start) // count
        if stride not in (24, 36, 44, 60):
            raise ValueError(f"{name}: unsupported vertex stride {stride}")
        positions = [struct.unpack_from("<3f", data, start + i * stride)
                     for i in range(count)]
        if not all(math.isfinite(v) and abs(v) < 100000
                   for point in positions for v in point):
            raise ValueError(f"{name}: invalid vertex")
        uv_offset = 28 if stride >= 36 else 16
        uv_points = [struct.unpack_from("<2f", data,
                                        start + i * stride + uv_offset)
                     for i in range(count)]
        vertices.append(positions)
        uvs.append(uv_points)

    triangles = []
    triangle_uvs = []
    triangle_materials = []
    cursor = index_start
    for stream, vertex_count, triangle_count, material_index in materials:
        byte_count = triangle_count * 6
        if cursor + byte_count > index_end:
            raise ValueError(f"{name}: index overflow")
        for p in range(cursor, cursor + byte_count, 6):
            indices = struct.unpack_from("<3H", data, p)
            if max(indices) >= len(vertices[stream]):
                raise ValueError(f"{name}: vertex index")
            triangles.append(tuple(vertices[stream][i] for i in indices))
            triangle_uvs.append(tuple(uvs[stream][i] for i in indices))
            triangle_materials.append(
                texture_ids[material_index] if material_index < len(texture_ids)
                else 0)
        cursor += byte_count
    return {"name": name, "triangles": triangles, "uvs": triangle_uvs,
            "texture_ids": triangle_materials}


def objects(data: bytes):
    result = []
    def walk(begin: int, end: int):
        for tag, start, finish in chunks(data, begin, end):
            if tag == 0x80134010:
                value = parse_solid(data, start, finish)
                if value is not None:
                    result.append(value)
            elif tag in (0x80134000, 0x80134001):
                walk(start, finish)
    walk(0, len(data))
    return result


def hash_name(name: str) -> int:
    value = 0xFFFFFFFF
    for byte in name.encode("ascii"):
        value = (value * 33 + byte) & 0xFFFFFFFF
    return value


def hash_vlt(text: str) -> int:
    """Match the VLT hash used by the original ``attributes.bin`` exports."""
    data = text.encode("ascii")
    a, b, c = 0x9E3779B9, 0x9E3779B9, 0xABCDEF00
    index = 0

    def mix(left: int, middle: int, right: int):
        mask = 0xFFFFFFFF
        for shift, target in ((13, 0), (8, 1), (13, 2), (12, 0),
                              (16, 1), (5, 2), (3, 0), (10, 1), (15, 2)):
            if target == 0:
                left = ((left - middle - right) & mask) ^ (right >> shift)
            elif target == 1:
                middle = ((middle - right - left) & mask) ^ (
                    (left << shift) & mask)
            else:
                right = ((right - left - middle) & mask) ^ (middle >> shift)
        return left & mask, middle & mask, right & mask

    while len(data) - index >= 12:
        x, y, z = struct.unpack_from("<III", data, index)
        a, b, c = mix((a + x) & 0xFFFFFFFF,
                      (b + y) & 0xFFFFFFFF,
                      (c + z) & 0xFFFFFFFF)
        index += 12
    c = (c + len(data)) & 0xFFFFFFFF
    for offset, byte in enumerate(data[index:]):
        if offset < 4:
            a = (a + (byte << (offset * 8))) & 0xFFFFFFFF
        elif offset < 8:
            b = (b + (byte << ((offset - 4) * 8))) & 0xFFFFFFFF
        else:
            c = (c + (byte << ((offset - 7) * 8))) & 0xFFFFFFFF
    return mix(a, b, c)[2]


def original_tire_offsets(game: Path, model: str):
    """Read the bounded ``ecar`` tire table from the original attributes VPAK.

    Only four wheel centers and radii are emitted to generated metadata; no
    proprietary VPAK bytes are copied to the repository or runtime pack.
    """
    source = game / "GLOBAL" / "attributes.bin"
    if not source.is_file():
        return None
    data = source.read_bytes()
    if len(data) < 16:
        return None
    magic, count, string_offset, string_size = struct.unpack_from(
        "<4I", data, 0)
    if magic != 0x4B415056 or count > 1024 or \
            string_offset + string_size > len(data):
        raise ValueError("attributes.bin VPAK header")
    target_key = hash_vlt(model.lower())
    ecar_class = hash_vlt("ecar")
    for index in range(count):
        entry = 16 + index * 20
        if entry + 20 > len(data):
            raise ValueError("attributes.bin VPAK table")
        name_offset, raw_size, vlt_size, raw_offset, vlt_offset = \
            struct.unpack_from("<5I", data, entry)
        if (name_offset >= string_size or raw_offset + raw_size > len(data) or
                vlt_offset + vlt_size > len(data)):
            raise ValueError("attributes.bin VPAK bounds")
        raw = bytearray(data[raw_offset:raw_offset + raw_size])
        vlt = bytearray(data[vlt_offset:vlt_offset + vlt_size])
        exports = []
        cursor = 0
        while cursor < len(vlt):
            if cursor + 8 > len(vlt):
                raise ValueError("attributes.bin chunk header")
            tag, size = struct.unpack_from("<II", vlt, cursor)
            start, finish = cursor + 8, cursor + size
            if finish > len(vlt) or size < 8:
                raise ValueError("attributes.bin chunk bounds")
            if tag == 0x5074724E:  # PtnR relocation table
                target = raw
                for position in range(start, finish - 11, 12):
                    offset, kind, target_index, destination = \
                        struct.unpack_from("<IHHI", vlt, position)
                    if kind == 0:
                        break
                    if kind == 2:
                        if target_index not in (0, 1):
                            raise ValueError("attributes.bin relocation target")
                        target = vlt if target_index == 0 else raw
                    elif kind in (1, 3):
                        if offset + 4 > len(target) or destination > len(raw):
                            raise ValueError("attributes.bin relocation bounds")
                        struct.pack_into("<I", target, offset, destination)
                    else:
                        raise ValueError("attributes.bin relocation kind")
            elif tag == 0x4578704E:  # ExpN export table
                if start + 4 > finish:
                    raise ValueError("attributes.bin export header")
                export_count = struct.unpack_from("<I", vlt, start)[0]
                if export_count > 4096 or start + 4 + export_count * 20 > finish:
                    raise ValueError("attributes.bin export bounds")
                for position in range(start + 4,
                                      start + 4 + export_count * 20, 20):
                    key, kind, zero, export_size, export_offset = \
                        struct.unpack_from("<5I", vlt, position)
                    if zero or export_offset + export_size > len(vlt):
                        raise ValueError("attributes.bin export payload")
                    exports.append((kind, export_offset, export_size))
            cursor = finish
        for kind, offset, size in exports:
            if kind != 0x8E112EB7 or size < 32 or offset + 32 > len(vlt):
                continue
            key, cls, _parent, _reserved, zero, _fields, _types, layout = \
                struct.unpack_from("<8I", vlt, offset)
            if zero or cls != ecar_class or key != target_key:
                continue
            if layout + 8 + 4 * 16 > len(raw):
                raise ValueError("ecar tire layout bounds")
            capacity, wheel_count, stride, _flags = struct.unpack_from(
                "<4H", raw, layout)
            if (capacity, wheel_count, stride) != (4, 4, 16):
                raise ValueError("ecar tire layout")
            tires = [struct.unpack_from("<4f", raw, layout + 16 + n * 16)
                     for n in range(4)]
            if not all(all(math.isfinite(value) for value in tire) and
                       abs(tire[0]) < 4.0 and abs(tire[1]) < 4.0 and
                       0.1 < tire[3] < 1.0 for tire in tires):
                raise ValueError("ecar tire bounds")
            return tires
    return None


def load_textures(game: Path, model_root: Path, wanted: set[int]):
    found = {}
    candidates = [model_root / "TEXTURES.BIN", game / "CARS" / "TEXTURES.BIN",
                  model_root / "VINYLS.BIN",
                  game / "GLOBAL" / "GLOBALA.BUN",
                  game / "GLOBAL" / "GLOBALB.BUN",
                  game / "GLOBAL" / "GlobalB.lzc"]
    for path in candidates:
        if not path.is_file():
            continue
        rows, _, _ = collect_bun(path, wanted - set(found))
        found.update(rows)
        if found.keys() >= wanted:
            break
    return found


def approximate_silver_skin(record: dict):
    """Composite a vinyl overlay over the BMW's documented silver base.

    The PC car stores the career skin as a material name while the reusable
    vinyl overlay lives in VINYLS.BIN. Karl's preparation script performs the
    same reconstruction with Pillow; keeping it byte-oriented here preserves
    the converter's stdlib-only and disposable-output contract.
    """
    base = (195, 201, 208)
    source = record["pixels"]
    pixels = bytearray(len(source))
    for offset in range(0, len(source), 4):
        alpha = source[offset + 3]
        inverse = 255 - alpha
        for channel in range(3):
            pixels[offset + channel] = (
                base[channel] * inverse + source[offset + channel] * alpha
            ) // 255
        pixels[offset + 3] = 255
    return {**record, "name": "BMWM3GTRE46_PSRTEST on approximate silver base",
            "pixels": bytes(pixels)}


def resize_rgba(image: bytes, width: int, height: int, size: int = 124):
    return resize_nearest(image, width, height, size, size)


def select_model_objects(all_objects: list[dict], model: str, lod: str):
    """Select a stable body/wheel subset for civilian or police vehicles.

    Police geometry uses damage-state names (``DAMAGE0_*_A``) instead of the
    civilian ``BASE/KIT00`` layout. Keeping that naming knowledge in the
    converter lets the NFCT/NFAW format and runtime stay model agnostic.
    """
    if model.startswith("COP"):
        police_lod = lod if lod in "ABCD" else "C"
        prefix = f"{model}_KIT00_DAMAGE0_"
        parts = (
            "BODY", "COP_LIGHTS", "FRONT_BUMPER", "FRONT_WINDOW", "HOOD",
            "LEFT_BRAKELIGHT", "LEFT_DOOR", "LEFT_HEADLIGHT",
            "LEFT_REAR_DOOR", "REAR_BUMPER", "RIGHT_BRAKELIGHT",
            "RIGHT_DOOR", "RIGHT_HEADLIGHT", "RIGHT_REAR_DOOR", "TRUNK",
        )
        names = {prefix + part + "_" + police_lod for part in parts}
        wheel_name = f"{model}_KIT00_FRONT_TIRE_{police_lod}"
    else:
        names = {f"{model}_BASE_{lod}", f"{model}_KIT00_BODY_{lod}",
                 f"{model}_KIT00_FRONT_WINDOW_{lod}"}
        wheel_name = f"{model}_KIT00_FRONT_TIRE_{lod}"
    selected = [item for item in all_objects if item["name"] in names]
    wheel = next((item for item in all_objects
                  if item["name"] == wheel_name), None)
    return selected, wheel


def build_model(game: Path, output: Path, model: str, lod: str = "C"):
    root = game / "CARS" / model
    geometry_path = root / "GEOMETRY.BIN"
    if not geometry_path.is_file():
        raise FileNotFoundError(geometry_path)
    all_objects = objects(geometry_path.read_bytes())
    selected, wheel = select_model_objects(all_objects, model, lod)
    if not selected or wheel is None:
        raise ValueError(f"{model}: selected geometry or wheel is missing")
    tire_offsets = original_tire_offsets(game, model)
    wanted = {key for item in selected + [wheel]
              for key in item["texture_ids"] if key != 0}
    wanted.add(hash_name("WINDOW_FRONT"))
    vinyl_hash = hash_name(f"{model}_PSRTEST")
    textures = load_textures(game, root, wanted | {vinyl_hash})
    if model == "BMWM3GTRE46":
        skin_hash = hash_name(f"{model}_SKIN1")
        vinyl = textures.get(vinyl_hash)
        if skin_hash in wanted and skin_hash not in textures and vinyl is not None:
            textures[skin_hash] = approximate_silver_skin(vinyl)
    remap = {hash_name(name): hash_name("WINDOW_FRONT") for name in (
        "WINDOW_LEFT_FRONT", "WINDOW_LEFT_REAR", "WINDOW_RIGHT_FRONT",
        "WINDOW_RIGHT_REAR")}
    used = sorted({remap.get(key, key) for key in wanted})
    missing = [f"0x{key:08x}" for key in used if key not in textures]
    fallback_colors = {**OPPONENT_FALLBACK_COLORS, **POLICE_FALLBACK_COLORS}
    if missing and model in fallback_colors:
        # The installed PC pack keeps the career paint/decal records in a
        # shared bundle that is not always present in the loose CARS files.
        # Keep the geometry usable with a deterministic career-color swatch; the report
        # records this bounded fallback so a later texture converter can
        # replace it without changing the NFCT layout.
        fallback = bytes(fallback_colors[model])
        for key in used:
            if key not in textures:
                textures[key] = {
                    "name": f"{model}_FALLBACK_{key:08x}",
                    "width": 1,
                    "height": 1,
                    "pixels": fallback,
                }
        missing = []
    if missing:
        raise ValueError(f"{model}: unresolved traffic materials {missing}")
    atlas_size = 512
    slot_size = 124
    atlas = bytearray(atlas_size * atlas_size * 4)
    slots = {}
    for index, key in enumerate(used):
        if index >= 16:
            raise ValueError(f"{model}: traffic atlas exceeds 16 materials")
        row, column = divmod(index, 4)
        x, y = column * 128 + 2, row * 128 + 2
        record = textures[key]
        pixels = resize_rgba(record["pixels"], record["width"], record["height"],
                             slot_size)
        if "WINDOW" in record["name"]:
            for p in range(3, len(pixels), 4):
                pixels = pixels[:p] + b"\xff" + pixels[p + 1:]
        for source_y in range(slot_size):
            source = source_y * slot_size * 4
            destination = ((y + source_y) * atlas_size + x) * 4
            atlas[destination:destination + slot_size * 4] = \
                pixels[source:source + slot_size * 4]
        slots[key] = (x, y)

    triangles = []
    parts = []
    wheel_y = [point[1] for tri in wheel["triangles"] for point in tri]
    wheel_y_sum = min(wheel_y) + max(wheel_y)
    def add(item, part=0, offset=(0.0, 0.0, 0.0), mirror=False):
        for tri, uv, key in zip(item["triangles"], item["uvs"],
                                item["texture_ids"]):
            key = remap.get(key, key)
            if key not in slots:
                continue
            atlas_x, atlas_y = slots[key]
            packed = []
            for px, py, pz in tri:
                if part:
                    py = wheel_y_sum - py
                if mirror:
                    py = -py
                # Original vehicle convention: original Y is forward. Rotate
                # into the runtime's XY ground plane and keep Z vertical.
                packed.extend((-py + offset[0], px + offset[1],
                               pz + offset[2] + 0.07))
            mapped = []
            for u, v in uv:
                if not math.isfinite(u + v) or abs(u) > 8 or abs(v) > 8:
                    raise ValueError(f"{model}: invalid UV")
                mapped.extend(((atlas_x + max(0.0, min(1.0, u)) * 123.0 + .5)
                               / atlas_size,
                               (atlas_y + max(0.0, min(1.0, v)) * 123.0 + .5)
                               / atlas_size))
            triangles.append((*packed, *mapped, 0xFFFFFFFF))
            parts.append(part)

    for item in selected:
        # Keep police light geometry distinguishable from the body so the
        # bounded pursuit renderer can reserve a small prefix for it without
        # scanning or duplicating the full mesh.
        semantic_part = (5 if model.startswith("COP") and
                         "_COP_LIGHTS_" in item["name"] else 0)
        add(item, semantic_part)
    # Four wheel instances preserve the same bounded layout used by Karl's
    # traffic preparation; NFAW records the part for runtime wheel rotation.
    pivots = []
    for wheel_index, (axle, side) in enumerate(((0, 0), (0, 1),
                                                 (1, 0), (1, 1))):
        if tire_offsets is None:
            longitudinal = (1.35, -1.35)[axle]
            lateral = (.72, -.72)[side]
            vertical = .29
            pivot = (-lateral, longitudinal, .36)
        else:
            original = tire_offsets[wheel_index]
            longitudinal, lateral, vertical = original[0], original[1], \
                .29 + original[2]
            pivot = (-original[1], original[0], .36 + original[2])
        offset = (longitudinal, lateral, vertical)
        pivots.extend(pivot)
        # The NFAW part order remains front-left/front-right/rear-left/rear-right.
        part = 1 + axle * 2 + side
        add(wheel, part, offset, side == 1)
    if len(triangles) > 6000:
        raise ValueError(f"{model}: traffic triangle budget exceeded")
    output.mkdir(parents=True, exist_ok=True)
    with (output / "car.nfc").open("wb") as file:
        file.write(struct.pack("<4sII", b"NFCT", 1, len(triangles)))
        for triangle in triangles:
            file.write(struct.pack("<15fI", *triangle))
    mesh_radius = max(math.hypot(point[0], point[2])
                      for tri in wheel["triangles"] for point in tri)
    radius = (tire_offsets[0][3] if tire_offsets is not None
              else mesh_radius)
    with (output / "car.nfa").open("wb") as file:
        file.write(struct.pack("<4sII15f", b"NFAW", 1, len(triangles),
                               *pivots, radius, 0.0, 0.0))
        file.write(bytes(parts))
    (output / "car.rgba").write_bytes(atlas)
    report = {"schema": "nfsmw-traffic-model/v1", "source": model,
              "lod": lod, "triangles": len(triangles), "materials": len(used),
              "atlas": [atlas_size, atlas_size], "wheel_radius": radius,
              "mesh_wheel_radius": mesh_radius,
              "original_tire_offsets": tire_offsets,
              "limitations": ["opaque glass approximation",
                              "procedural brake lamps are used until the original traffic-light material is mapped",
                              "original traffic material switching pending"]}
    if tire_offsets is not None:
        report["axle_alignment"] = "original GLOBAL/attributes.bin ecar offsets"
    else:
        report["axle_alignment"] = "bounded provisional offsets"
        report["limitations"].append(
            "original ecar tire offsets unavailable; provisional pivots used")
    if model in OPPONENT_FALLBACK_COLORS:
        report["purpose"] = "race_opponent_fallback"
        report["limitations"] = [
            "career paint/decal records absent from loose PC bundles use a deterministic model-color swatch",
            "opaque glass approximation",
            "procedural brake lamps are used until the original traffic-light material is mapped",
            "original traffic material switching pending",
        ]
    if model == "BMWM3GTRE46":
        report["purpose"] = "player_vehicle"
        report["limitations"] = [
            "opaque glass approximation",
            "BMWM3GTRE46_SKIN1 uses VINYLS.BIN over an approximate silver base",
            "original career vinyl configuration is not decoded",
        ]
    if model in POLICE_FALLBACK_COLORS:
        report["purpose"] = "police_pursuit"
        report["limitations"] = [
            "damage0 police body and light geometry are selected at the requested LOD",
            "unresolved police materials use a deterministic dark-blue swatch",
            "cop light animation and original damage states remain pending",
            "procedural pursuit physics remains independent from the model pack",
        ]
    if tire_offsets is None:
        report["limitations"].append(
            "original ecar tire offsets unavailable; provisional pivots used")
    (output / "car.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    print(json.dumps(report))


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("game", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--models", nargs="+", default=["TRAF4DSEDA", "TRAFTAXI"])
    parser.add_argument("--lod", choices=("A", "B", "C", "D", "E"), default="C")
    args = parser.parse_args()
    for model in args.models:
        build_model(args.game, args.output / model, model, args.lod)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
