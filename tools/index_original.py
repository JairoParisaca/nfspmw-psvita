#!/usr/bin/env python3
"""Create a private, reproducible inventory of a PC NFSMW installation.

The tool only reads the source tree. It never copies or transforms game files;
callers should place the JSON output under NFSMW_PORT_WORK_ROOT.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from collections import defaultdict
from datetime import datetime, timezone
from pathlib import Path
from typing import Iterable


CHUNK_SIZE = 1024 * 1024


def _inside(path: Path, root: Path) -> bool:
    try:
        path.relative_to(root)
    except ValueError:
        return False
    return True


def classify(relative: str) -> str:
    """Classify by stable path semantics across PC editions."""

    path = Path(relative)
    parts = tuple(part.upper() for part in path.parts)
    suffix = path.suffix.lower()
    name = path.name.upper()

    if suffix in {".exe", ".dll", ".url", ".reg"}:
        return "program_or_metadata"
    if parts and parts[0] == "CARS":
        if name == "GEOMETRY.BIN":
            return "car_geometry"
        if name == "TEXTURES.BIN":
            return "car_texture"
        if name in {"VINYLS.BIN", "PREVINYL.BIN"}:
            return "car_customization"
        return "car_resource"
    if parts and parts[0] == "TRACKS":
        if name == "TRACKMAPS.BIN" or name.startswith("MINI_MAP"):
            return "track_map"
        if name.endswith(".BUN"):
            return "track_bundle"
        return "track_resource"
    if parts and parts[0] == "FRONTEND":
        if "PLATFORMS" in parts and suffix == ".BIN":
            return "frontend_3d"
        return "frontend_resource"
    if parts and parts[0] == "GLOBAL":
        if name.startswith("HUD"):
            return "hud_resource"
        return "global_resource"
    if parts and parts[0] == "LANGUAGES":
        return "language"
    if parts and parts[0] == "SUBTITLES":
        return "subtitle"
    if parts and parts[0] == "NIS":
        return "cinematic_bundle"
    if suffix in {".bun", ".big", ".mus", ".abk"}:
        return "bundle_or_audio_container"
    if suffix in {".lzc", ".jdlz"}:
        return "compressed_resource"
    if suffix == ".vp6":
        return "movie"
    if suffix in {".gin", ".mpf"} or "SOUND" in parts:
        return "audio"
    if suffix in {".bin", ".idx", ".tpk", ".dyn", ".evt", ".csi", ".hoo"}:
        return "binary_resource"
    return "other"


def iter_files(root: Path) -> Iterable[Path]:
    for path in sorted(root.rglob("*"), key=lambda item: item.as_posix().lower()):
        if path.is_file() and not path.is_symlink():
            yield path


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        while True:
            block = stream.read(CHUNK_SIZE)
            if not block:
                break
            digest.update(block)
    return digest.hexdigest()


def build_manifest(root: Path, include_hashes: bool) -> dict:
    files = []
    top_level = defaultdict(lambda: {"files": 0, "bytes": 0})
    categories = defaultdict(lambda: {"files": 0, "bytes": 0})
    total_bytes = 0

    for path in iter_files(root):
        relative = path.relative_to(root).as_posix()
        category = classify(relative)
        size = path.stat().st_size
        record = {
            "path": relative,
            "size": size,
            "extension": path.suffix.lower(),
            "category": category,
        }
        if include_hashes:
            record["sha256"] = sha256(path)
        files.append(record)

        top = Path(relative).parts[0] if Path(relative).parts else ""
        top_level[top]["files"] += 1
        top_level[top]["bytes"] += size
        categories[category]["files"] += 1
        categories[category]["bytes"] += size
        total_bytes += size

    return {
        "schema": "nfsmw-original-index/v1",
        "generated_at_utc": datetime.now(timezone.utc).isoformat(),
        "source_root": str(root),
        "hash_algorithm": "sha256" if include_hashes else None,
        "totals": {"files": len(files), "bytes": total_bytes},
        "top_level": dict(sorted(top_level.items())),
        "categories": dict(sorted(categories.items())),
        "files": files,
    }


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Index an original NFSMW installation without copying it."
    )
    parser.add_argument("root", type=Path, help="original game installation")
    parser.add_argument(
        "--output", type=Path, default=Path("-"),
        help="JSON destination; '-' writes to stdout (default)",
    )
    parser.add_argument(
        "--no-hash", action="store_true",
        help="skip SHA-256 for a fast inventory pass",
    )
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    root = args.root.expanduser().resolve()
    if not root.is_dir():
        print(f"error: source directory does not exist: {root}", file=sys.stderr)
        return 2

    if args.output != Path("-"):
        output = args.output.expanduser().resolve()
        if _inside(output, root):
            print("error: output must not be inside the game directory", file=sys.stderr)
            return 2
    else:
        output = None

    manifest = build_manifest(root, include_hashes=not args.no_hash)
    encoded = json.dumps(manifest, ensure_ascii=False, indent=2) + "\n"
    if output is None:
        sys.stdout.write(encoded)
    else:
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_text(encoded, encoding="utf-8")
        print(
            f"indexed {manifest['totals']['files']} files, "
            f"{manifest['totals']['bytes']} bytes -> {output}"
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
