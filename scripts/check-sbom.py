#!/usr/bin/env python3
"""Verify that a generated SPDX SBOM enumerates Nuski and core Aeris dependencies."""
import json
import sys
from pathlib import Path


def main() -> None:
    if len(sys.argv) != 2:
        raise SystemExit(f'Usage: {sys.argv[0]} <sbom.json>')
    doc = json.loads(Path(sys.argv[1]).read_text(encoding='utf-8'))
    packages = doc.get('packages', [])
    if len(packages) < 5:
        raise SystemExit(f'SBOM must enumerate bundled dependencies (found {len(packages)})')
    names = [pkg.get('name', '').lower() for pkg in packages]
    required = [
        ('Nuski', 'nuski'),
        ('OpenSSL', 'openssl'),
        ('libsodium', 'sodium'),
        ('libzip', 'libzip'),
        ('ZXing-C++', 'zxing'),
    ]
    for label, token in required:
        if not any(token in name for name in names):
            raise SystemExit(f'SBOM missing {label}')


if __name__ == '__main__':
    main()
