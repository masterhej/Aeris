#!/usr/bin/env python3
"""Add CMake and vcpkg dependency evidence (including Nuski) to Syft's SPDX inventory."""
import argparse
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
NUSKI_COMMERCIAL_LICENSE_ID = 'LicenseRef-Nuski-Commercial'
NUSKI_COMMERCIAL_FALLBACK_TEXT = (
    'Nuski Commercial License Reference (LicenseRef-Nuski-Commercial).\n'
    'Commercial use requires a valid Nuski Commercial End-User License Agreement '
    'issued by Cyber System Technologies LLC; otherwise use is governed solely '
    'by GPL-3.0-only. See https://cyberfracture.com/nuski/license.'
)


def package_uses_license_ref(pkg: dict, license_id: str) -> bool:
    for field in ('licenseDeclared', 'licenseConcluded'):
        value = pkg.get(field)
        if isinstance(value, str) and license_id in value:
            return True
    info_from_files = pkg.get('licenseInfoFromFiles')
    if isinstance(info_from_files, list):
        if any(isinstance(item, str) and license_id in item for item in info_from_files):
            return True
    return False


def load_nuski_commercial_text() -> str:
    notice_path = ROOT / 'licenses' / f'{NUSKI_COMMERCIAL_LICENSE_ID}.txt'
    if notice_path.is_file():
        text = notice_path.read_text(encoding='utf-8').strip()
        if text:
            return text
    return NUSKI_COMMERCIAL_FALLBACK_TEXT


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('sbom')
    parser.add_argument('--vcpkg')
    parser.add_argument('--build', default='build-release')
    args = parser.parse_args()

    sbom_path = Path(args.sbom)
    doc = json.loads(sbom_path.read_text(encoding='utf-8'))
    metadata = json.loads((Path(args.build) / 'dependencies.json').read_text(encoding='utf-8'))

    if args.vcpkg:
        status = Path(args.vcpkg).parent / 'vcpkg/status'
        if status.exists():
            for paragraph in status.read_text(encoding='utf-8').split('\n\n'):
                fields = dict(line.split(': ', 1) for line in paragraph.splitlines() if ': ' in line)
                name = {'nu-book-zxing-cpp': 'zxing-cpp'}.get(fields.get('Package'), fields.get('Package'))
                if name in metadata and fields.get('Version'):
                    metadata[name]['version'] = fields['Version']

    packages = [
        pkg for pkg in doc.setdefault('packages', [])
        if not pkg.get('SPDXID', '').startswith('SPDXRef-Aeris-Dependency-')
    ]
    relationships = [
        rel for rel in doc.setdefault('relationships', [])
        if not rel.get('relatedSpdxElement', '').startswith('SPDXRef-Aeris-Dependency-')
    ]
    doc['packages'] = packages
    doc['relationships'] = relationships

    doc_id = doc.get('SPDXID', 'SPDXRef-DOCUMENT')
    for name, info in metadata.items():
        ident = 'SPDXRef-Aeris-Dependency-' + name
        package = {
            'name': name,
            'SPDXID': ident,
            'versionInfo': info.get('version') or 'NOASSERTION',
            'downloadLocation': info['source'],
            'filesAnalyzed': False,
            'licenseConcluded': 'NOASSERTION',
            'licenseDeclared': info['license'],
            'copyrightText': 'NOASSERTION',
            'comment': info.get(
                'comment',
                'Direct build dependency, recorded by CMake and the pinned dependency manager.',
            ),
        }
        packages.append(package)
        relationships.append({
            'spdxElementId': doc_id,
            'relationshipType': 'DESCRIBES',
            'relatedSpdxElement': ident,
        })

    if any(package_uses_license_ref(pkg, NUSKI_COMMERCIAL_LICENSE_ID) for pkg in packages):
        extracted = [
            info for info in (doc.get('hasExtractedLicensingInfos') or [])
            if not (isinstance(info, dict) and info.get('licenseId') == NUSKI_COMMERCIAL_LICENSE_ID)
        ]
        extracted.append({
            'licenseId': NUSKI_COMMERCIAL_LICENSE_ID,
            'name': 'Nuski Commercial License Reference',
            'extractedText': load_nuski_commercial_text(),
            'seeAlsos': ['https://cyberfracture.com/nuski/license'],
        })
        doc['hasExtractedLicensingInfos'] = extracted

    sbom_path.write_text(json.dumps(doc, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
