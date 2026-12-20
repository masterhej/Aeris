#!/usr/bin/env python3
"""Generate C++20 embedded byte spans for core application assets."""
import argparse
import sys
from pathlib import Path


def format_bytes(data: bytes) -> str:
    lines = []
    for offset in range(0, len(data), 16):
        chunk = data[offset : offset + 16]
        lines.append("    " + ", ".join(f"0x{b:02x}u" for b in chunk) + ",")
    return "\n".join(lines)


def write_if_changed(path: Path, text: str) -> None:
    encoded = text.encode("utf-8")
    if not path.exists() or path.read_bytes() != encoded:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(encoded)


def generate(icon_path: Path, license_path: Path, notices_path: Path, out_dir: Path) -> None:
    icon_bytes = icon_path.read_bytes()
    license_bytes = license_path.read_bytes()
    notices_bytes = notices_path.read_bytes()

    header = """#pragma once
#include <cstdint>
#include <span>
#include <string_view>

namespace aeris::assets {
std::span<const std::uint8_t> appIconPng();
std::string_view licenseText();
std::string_view thirdPartyNoticesText();
} // namespace aeris::assets
"""

    source = f"""#include "aeris_assets.h"
#include <array>

namespace aeris::assets {{
namespace {{
constexpr std::array<std::uint8_t, {len(icon_bytes)}> kAppIconPng = {{
{format_bytes(icon_bytes)}
}};
constexpr std::array<std::uint8_t, {len(license_bytes)}> kLicenseBytes = {{
{format_bytes(license_bytes)}
}};
constexpr std::array<std::uint8_t, {len(notices_bytes)}> kNoticesBytes = {{
{format_bytes(notices_bytes)}
}};
}} // namespace

std::span<const std::uint8_t> appIconPng() {{
    return kAppIconPng;
}}

std::string_view licenseText() {{
    return {{reinterpret_cast<const char *>(kLicenseBytes.data()), kLicenseBytes.size()}};
}}

std::string_view thirdPartyNoticesText() {{
    return {{reinterpret_cast<const char *>(kNoticesBytes.data()), kNoticesBytes.size()}};
}}
}} // namespace aeris::assets
"""

    write_if_changed(out_dir / "aeris_assets.h", header)
    write_if_changed(out_dir / "aeris_assets.cpp", source)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--icon", type=Path, required=True)
    parser.add_argument("--license", type=Path, required=True)
    parser.add_argument("--notices", type=Path, required=True)
    parser.add_argument("--out-dir", type=Path, required=True)
    args = parser.parse_args()
    generate(args.icon, args.license, args.notices, args.out_dir)
    return 0


if __name__ == "__main__":
    sys.exit(main())
