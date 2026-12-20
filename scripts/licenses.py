#!/usr/bin/env python3
"""Collect full notices from the actual dependency installation used for a package."""
import argparse
import shutil
from pathlib import Path


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('destination')
    parser.add_argument('--vcpkg')
    parser.add_argument('--nuski', help='Optional Nuski checkout or SDK directory for extra license texts')
    args = parser.parse_args()

    root = Path(__file__).resolve().parents[1]
    out = Path(args.destination)
    out.mkdir(parents=True, exist_ok=True)

    shutil.copytree(root / 'licenses', out, dirs_exist_ok=True)
    shutil.copy2(root / 'LICENSE', out / 'Aeris-GPL-3.0.txt')

    if args.vcpkg:
        for source in Path(args.vcpkg).glob('share/*/copyright'):
            shutil.copy2(source, out / (source.parent.name + '-copyright.txt'))

    if args.nuski:
        nuski_base = Path(args.nuski)
        licenses_dir = nuski_base / 'LICENSES'
        if licenses_dir.is_dir():
            shutil.copytree(licenses_dir, out / 'Nuski', dirs_exist_ok=True)
        for pattern in ('LICENSE*', 'NOTICE*', 'COPYING*'):
            for source in nuski_base.glob(pattern):
                if source.is_file():
                    shutil.copy2(source, out / ('Nuski-' + source.name))

    # Debian copyright files cover runtime and bundled transitive dependencies.
    if Path('/var/lib/dpkg/status').exists():
        for source in Path('/usr/share/doc').glob('*/copyright'):
            shutil.copy2(source, out / ('debian-' + source.parent.name + '.txt'))

    for required in ('Aeris-GPL-3.0.txt', 'Nuski-GPL-3.0.txt', 'Unicode-3.0.txt'):
        if not (out / required).exists():
            raise SystemExit(f'Missing required license text: {required}')


if __name__ == '__main__':
    main()
