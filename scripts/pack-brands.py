#!/usr/bin/env python3
"""Build deterministic uncompressed brands.pak (ZIP_STORED) from assets/brands/."""
import argparse
import hashlib
import json
import sys
import zipfile
from pathlib import Path

FIXED_DATE = (1980, 1, 1, 0, 0, 0)


def collect_entries(brands_dir: Path) -> list[tuple[str, Path]]:
    catalog_path = brands_dir / "catalog.json"
    catalog = json.loads(catalog_path.read_text(encoding="utf-8"))
    entries: list[tuple[str, Path]] = [("catalog.json", catalog_path)]
    seen: set[str] = {"catalog.json"}
    for row in catalog.get("icons", []):
        ident = row["id"]
        name = f"{ident}.png"
        if name in seen:
            raise ValueError(f"Duplicate brand asset entry: {name}")
        seen.add(name)
        asset_path = brands_dir / name
        if not asset_path.is_file():
            raise FileNotFoundError(f"Missing brand PNG: {asset_path}")
        entries.append((name, asset_path))
    entries.sort(key=lambda item: item[0].encode("utf-8"))
    return entries


def build_pak(brands_dir: Path, output_path: Path) -> str:
    entries = collect_entries(brands_dir)
    output_path.parent.mkdir(parents=True, exist_ok=True)
    tmp_path = output_path.with_suffix(output_path.suffix + ".tmp")
    with zipfile.ZipFile(tmp_path, mode="w", compression=zipfile.ZIP_STORED) as zf:
        for arcname, src in entries:
            data = src.read_bytes()
            info = zipfile.ZipInfo(filename=arcname, date_time=FIXED_DATE)
            info.compress_type = zipfile.ZIP_STORED
            info.create_system = 3  # Unix
            info.external_attr = 0o100644 << 16
            zf.writestr(info, data)
    raw = tmp_path.read_bytes()
    digest = hashlib.sha256(raw).hexdigest()
    if output_path.exists() and output_path.read_bytes() == raw:
        tmp_path.unlink()
    else:
        tmp_path.replace(output_path)
    return digest


def main() -> int:
    root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--brands-dir", type=Path, default=root / "assets/brands")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    digest = build_pak(args.brands_dir, args.output)
    print(f"Packed {args.output.name} ({digest})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
