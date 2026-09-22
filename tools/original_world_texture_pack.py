#!/usr/bin/env python3
"""Prepare a bounded diffuse texture pack from the original world BUNs.

The reader is stdlib-only and handles the uncompressed 0x33310004/0x33320002
TPK layout used by most STREAML2RA scenery packs.  It deliberately leaves
per-texture JDLZ/HUFF records in the report for a later decoder pass; geometry
and material IDs remain usable with diagnostic colors when a texture is absent.
"""

from __future__ import annotations

import argparse
import json
import mmap
import struct
import sys
from pathlib import Path
from typing import Iterator


BPACK = 0xB3300000
MANIFEST = 0xB3310000
PAYLOAD = 0xB3320000
TEXTURE_HEADERS = 0x33310004
COMPRESSED_TEXTURES = 0x33310003
PAYLOAD_DATA = 0x33320002
HEADER_STRUCT = struct.Struct("<5I")


def chunks(data: mmap.mmap, begin: int, end: int) -> Iterator[tuple[int, int, int]]:
    cursor = begin
    while cursor < end:
        if cursor + 8 > end:
            return
        tag, size = struct.unpack_from("<II", data, cursor)
        payload = cursor + 8
        chunk_end = payload + size
        if chunk_end > end:
            return
        yield tag, payload, chunk_end
        cursor = chunk_end


def descendants(data: mmap.mmap, begin: int, end: int,
                wanted: set[int], depth: int = 0) -> Iterator[tuple[int, int, int]]:
    if depth > 8:
        return
    for tag, payload, chunk_end in chunks(data, begin, end):
        if tag in wanted:
            yield tag, payload, chunk_end
        if chunk_end - payload >= 8:
            yield from descendants(data, payload, chunk_end, wanted, depth + 1)


def rgb565(value: int) -> tuple[int, int, int]:
    red = ((value >> 11) & 0x1F) * 255 // 31
    green = ((value >> 5) & 0x3F) * 255 // 63
    blue = (value & 0x1F) * 255 // 31
    return red, green, blue


def decode_dxt(data: bytes, width: int, height: int, fmt: int) -> bytes | None:
    block_bytes = 8 if fmt == 0x22 else 16
    blocks_x = (width + 3) // 4
    blocks_y = (height + 3) // 4
    expected = blocks_x * blocks_y * block_bytes
    if len(data) < expected or width <= 0 or height <= 0:
        return None
    output = bytearray(width * height * 4)
    cursor = 0
    for by in range(blocks_y):
        for bx in range(blocks_x):
            alpha = [255] * 16
            if fmt == 0x24:
                for i in range(8):
                    packed = data[cursor + i]
                    alpha[2 * i] = (packed & 0x0F) * 17
                    alpha[2 * i + 1] = (packed >> 4) * 17
                cursor += 8
            elif fmt == 0x26:
                alpha0, alpha1 = data[cursor], data[cursor + 1]
                alpha_values = [alpha0, alpha1]
                if alpha0 > alpha1:
                    alpha_values.extend((
                        (6 * alpha0 + alpha1) // 7,
                        (5 * alpha0 + 2 * alpha1) // 7,
                        (4 * alpha0 + 3 * alpha1) // 7,
                        (3 * alpha0 + 4 * alpha1) // 7,
                        (2 * alpha0 + 5 * alpha1) // 7,
                        (alpha0 + 6 * alpha1) // 7,
                    ))
                else:
                    alpha_values.extend((
                        (4 * alpha0 + alpha1) // 5,
                        (3 * alpha0 + 2 * alpha1) // 5,
                        (2 * alpha0 + 3 * alpha1) // 5,
                        (alpha0 + 4 * alpha1) // 5,
                        0, 255,
                    ))
                selectors = int.from_bytes(data[cursor + 2:cursor + 8], "little")
                for i in range(16):
                    alpha[i] = alpha_values[(selectors >> (3 * i)) & 7]
                cursor += 8
            color0, color1, selectors = struct.unpack_from("<HHI", data, cursor)
            cursor += 8
            c0 = rgb565(color0)
            c1 = rgb565(color1)
            colors = [c0, c1]
            if color0 > color1 or fmt != 0x22:
                colors.extend(tuple((2 * c0[i] + c1[i]) // 3 for i in range(3))
                              for _ in [0])
                colors.extend(tuple((c0[i] + 2 * c1[i]) // 3 for i in range(3))
                              for _ in [0])
            else:
                colors.extend(tuple((c0[i] + c1[i]) // 2 for i in range(3))
                              for _ in [0])
                colors.append((0, 0, 0))
            for local in range(16):
                index = (selectors >> (2 * local)) & 3
                px = bx * 4 + local % 4
                py = by * 4 + local // 4
                if px >= width or py >= height:
                    continue
                destination = (py * width + px) * 4
                red, green, blue = colors[index]
                output[destination:destination + 4] = bytes(
                    (red, green, blue, alpha[local]))
    return bytes(output)


def decode_texture(raw: bytes, width: int, height: int, fmt: int,
                   palette: bytes = b"") -> bytes | None:
    if fmt in (0x22, 0x24, 0x26):
        return decode_dxt(raw, width, height, fmt)
    if fmt == 0x20 and len(raw) >= width * height * 4:
        output = bytearray(width * height * 4)
        for index in range(width * height):
            b, g, r, a = raw[index * 4:index * 4 + 4]
            output[index * 4:index * 4 + 4] = bytes((r, g, b, a))
        return bytes(output)
    if fmt in (0x08, 0x80, 0x81) and len(raw) >= width * height * 1:
        if len(palette) == 0 or len(palette) % 4:
            return None
        output = bytearray(width * height * 4)
        for index, value in enumerate(raw[:width * height]):
            start = value * 4
            if start + 4 > len(palette):
                return None
            b, g, r, a = palette[start:start + 4]
            output[index * 4:index * 4 + 4] = bytes((r, g, b, a))
        return bytes(output)
    return None


def resize_nearest(pixels: bytes, width: int, height: int,
                   target_width: int, target_height: int) -> bytes:
    if (width, height) == (target_width, target_height):
        return pixels
    output = bytearray(target_width * target_height * 4)
    for y in range(target_height):
        source_y = min(height - 1, y * height // target_height)
        for x in range(target_width):
            source_x = min(width - 1, x * width // target_width)
            source = (source_y * width + source_x) * 4
            destination = (y * target_width + x) * 4
            output[destination:destination + 4] = pixels[source:source + 4]
    return bytes(output)


def texture_dimensions(width: int, height: int, raw128: bool) -> tuple[int, int]:
    limit = 128 if raw128 else 64
    def reduced(value: int) -> int:
        result = 1
        while result * 2 <= value:
            result *= 2
        return max(8, min(limit, result))
    return reduced(width), reduced(height)


def read_material_ids(path: Path) -> tuple[dict[int, int], int]:
    if not path.is_file():
        return {}, 0
    manifest = json.loads(path.read_text(encoding="utf-8"))
    table = {int(item["hash"]): int(item["id"])
             for item in manifest.get("textures", [])}
    return table, len(table)


def _find_tags(data: mmap.mmap, tag: int, begin: int, end: int) -> Iterator[tuple[int, int, int]]:
    """Find a flat tag inside a BPACK payload.

    BPACK payloads are not a regular chunk tree: the texture header and
    payload records can be preceded by alignment bytes and sibling records.
    A bounded tag scan is therefore safer than treating the entire pack as a
    nested chunk stream (which silently missed the installed PC assets).
    """
    marker = struct.pack("<I", tag)
    cursor = data.find(marker, begin, end)
    while cursor >= 0:
        if cursor + 8 <= end:
            size = struct.unpack_from("<I", data, cursor + 4)[0]
            chunk_end = cursor + 8 + size
            if chunk_end <= end:
                yield tag, cursor + 8, chunk_end
        cursor = data.find(marker, cursor + 4, end)


def collect_bun(path: Path, wanted: set[int]) -> tuple[dict[int, dict], int, int]:
    found: dict[int, dict] = {}
    compressed = 0
    packs = 0
    if path.stat().st_size < 8:
        return found, packs, compressed
    with path.open("rb") as file, mmap.mmap(file.fileno(), 0,
                                              access=mmap.ACCESS_READ) as data:
        cursor = data.find(struct.pack("<I", BPACK))
        while cursor >= 0:
            if cursor + 8 > len(data):
                break
            size = struct.unpack_from("<I", data, cursor + 4)[0]
            payload = cursor + 8
            end = payload + size
            if end > len(data):
                cursor = data.find(struct.pack("<I", BPACK), cursor + 4)
                continue
            packs += 1
            header_chunks = list(_find_tags(data, TEXTURE_HEADERS, payload, end))
            header_chunks += list(_find_tags(data, COMPRESSED_TEXTURES,
                                              payload, end))
            payload_chunks = list(_find_tags(data, PAYLOAD_DATA, payload, end))
            if any(tag == COMPRESSED_TEXTURES for tag, _, _ in header_chunks):
                compressed += 1
            header_chunk = next((item for item in header_chunks
                                 if item[0] == TEXTURE_HEADERS), None)
            payload_chunk = payload_chunks[0] if payload_chunks else None
            if header_chunk is None or payload_chunk is None:
                cursor = data.find(struct.pack("<I", BPACK), cursor + 4)
                continue
            _, header_start, header_end = header_chunk
            _, payload_start, payload_end = payload_chunk
            headers = data[header_start:header_end]
            if len(headers) % 124:
                cursor = data.find(struct.pack("<I", BPACK), cursor + 4)
                continue
            payload_bytes = data[payload_start:payload_end]
            if len(payload_bytes) < 120:
                cursor = data.find(struct.pack("<I", BPACK), cursor + 4)
                continue
            for offset in range(0, len(headers), 124):
                record = headers[offset:offset + 124]
                texture_hash = struct.unpack_from("<I", record, 36)[0]
                if wanted and texture_hash not in wanted:
                    continue
                name = record[12:36].split(b"\0", 1)[0].decode(
                    "ascii", "ignore")
                image_offset, palette_offset, image_size, palette_size = \
                    struct.unpack_from("<4I", record, 48)
                width, height = struct.unpack_from("<2H", record, 68)
                fmt = record[74]
                # The first 120 bytes of 0x33320002 are a payload header;
                # record offsets address data after that prefix.
                image_offset += 120
                palette_offset += 120
                image_end = image_offset + image_size
                if image_end > len(payload_bytes):
                    continue
                palette_end = palette_offset + palette_size
                palette = (payload_bytes[palette_offset:palette_end]
                           if palette_end <= len(payload_bytes) else b"")
                pixels = decode_texture(payload_bytes[image_offset:image_end],
                                        width, height, fmt, palette)
                if pixels is None:
                    continue
                found.setdefault(texture_hash, {
                    "hash": texture_hash,
                    "name": name,
                    "width": width,
                    "height": height,
                    "format": fmt,
                    "pixels": pixels,
                })
            cursor = data.find(struct.pack("<I", BPACK), cursor + 4)
    return found, packs, compressed


def prepare(game_root: Path, output: Path, materials: Path,
            raw128: bool, scan_all: bool) -> dict:
    material_ids, material_count = read_material_ids(materials)
    wanted = set(material_ids)
    found: dict[int, dict] = {}
    packs = 0
    compressed_packs = 0
    source_paths = [game_root / Path("TRACKS") / "STREAML2RA.BUN",
                    game_root / Path("TRACKS") / "L2RA.BUN"]
    if scan_all:
        # The PC release keeps a small number of shared world textures in
        # GLOBAL/INGAME bundles. Scan all container-like files so those
        # records can fill exact hash misses without copying unrelated data.
        source_paths = sorted({path for path in game_root.rglob("*")
                               if path.is_file() and path.suffix.lower()
                               in {".bun", ".bin", ".lzc", ".tpk"}})
    scanned_sources: list[str] = []
    for path in source_paths:
        if not path.is_file():
            continue
        rows, pack_count, compressed = collect_bun(path, wanted - set(found))
        found.update(rows)
        packs += pack_count
        compressed_packs += compressed
        scanned_sources.append(str(path))
        if len(found) == len(wanted):
            break

    output.mkdir(parents=True, exist_ok=True)
    limit = max(material_ids.values(), default=0)
    records: list[tuple[int, int, int, int, int]] = []
    offset = 0
    with (output / "textures.nft").open("wb") as texture_file:
        for material_id in range(1, max(limit, material_count) + 1):
            texture = next((row for texture_hash, row in found.items()
                            if material_ids.get(texture_hash) == material_id), None)
            if texture is None:
                records.append((offset, 0, 0, 0, 0))
                continue
            width, height = texture_dimensions(texture["width"],
                                               texture["height"], raw128)
            pixels = resize_nearest(texture["pixels"], texture["width"],
                                    texture["height"], width, height)
            texture_file.write(pixels)
            records.append((offset, len(pixels), width, height,
                            int(all(pixels[i + 3] == 255
                                    for i in range(0, len(pixels), 4)))))
            offset += len(pixels)
    with (output / "textures.nfi").open("wb") as index:
        index.write(struct.pack("<4sII", b"NFTP", 2, len(records)))
        for record in records:
            index.write(HEADER_STRUCT.pack(*record))
    mapping = {str(texture_hash): material_ids[texture_hash]
               for texture_hash in material_ids}
    (output / "texture-map.json").write_text(
        json.dumps(mapping, indent=2), encoding="utf-8")
    report = {
        "schema": "nfsmw-original-world-textures/v1",
        "source": [str(game_root / "TRACKS" / "STREAML2RA.BUN"),
                   str(game_root / "TRACKS" / "L2RA.BUN")],
        "scan_mode": "all-containers" if scan_all else "tracks-only",
        "files_scanned": len(scanned_sources),
        "material_count": material_count,
        "records": len(records),
        "textures_found": len(found),
        "textures_missing": len(records) - len(found),
        "packs_scanned": packs,
        "compressed_packs_skipped": compressed_packs,
        "bytes": offset,
        "encoding": "RGBA8 raw",
        "size_limit": 128 if raw128 else 64,
        "limitations": [
            "compressed 0x33310003 texture packs are reported but skipped",
            "diffuse only; no normal/specular/lighting shaders",
            "shared bundles are searched by exact material hash",
        ],
    }
    (output / "textures.json").write_text(json.dumps(report, indent=2),
                                            encoding="utf-8")
    return report


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game_root", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--materials", type=Path, required=True,
                        help="world-materials.json from original_world_export")
    parser.add_argument("--raw128", action="store_true")
    parser.add_argument("--no-scan-all", action="store_true",
                        help="only scan TRACKS/STREAML2RA.BUN and L2RA.BUN")
    args = parser.parse_args(argv)
    try:
        report = prepare(args.game_root, args.output, args.materials,
                         args.raw128, not args.no_scan_all)
    except (OSError, ValueError, RuntimeError, struct.error) as error:
        print(f"original_world_texture_pack: {error}", file=sys.stderr)
        return 1
    print(json.dumps(report, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
