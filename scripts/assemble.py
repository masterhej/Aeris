#!/usr/bin/env python3
"""Verify release artifact inventory, generate source archive, PKGBUILD, provenance, and SHA256SUMS."""
import datetime
import hashlib
import json
import os
import re
import subprocess
from pathlib import Path

root = Path(__file__).resolve().parents[1]
out = root / 'release-assets'
out.mkdir(exist_ok=True)
version = re.search(r'project\(Aeris VERSION ([0-9.]+)', (root / 'CMakeLists.txt').read_text(encoding='utf-8'))[1]
ref = os.environ.get('GITHUB_REF', '')
if ref.startswith('refs/tags/') and ref != 'refs/tags/v' + version:
    raise SystemExit('Tag and CMake version differ')

expected = ['aeris_linux_amd64.AppImage', 'aeris_linux_arm64.AppImage', 'aeris_macos_universal.dmg']
expected += [f'aeris_windows_{a}{suffix}' for a in ('amd64', 'arm64') for suffix in ('.zip', '-setup.exe')]
expected += [
    f'aeris_{p}.sbom.json'
    for p in ('linux_amd64', 'linux_arm64', 'windows_amd64', 'windows_arm64', 'macos_universal')
]
for name in expected:
    if not (out / name).is_file() or (out / name).stat().st_size < 100:
        raise SystemExit('Missing/empty artifact: ' + name)

source = out / f'aeris-v{version}-source.tar.gz'
subprocess.run(
    ['git', 'archive', '--format=tar.gz', f'--prefix=aeris-{version}/', '-o', str(source), 'HEAD'],
    check=True,
    cwd=root,
)
digest = hashlib.sha256(source.read_bytes()).hexdigest()
recipe = (
    (root / 'packaging/aur/PKGBUILD.in').read_text(encoding='utf-8')
    .replace('@VERSION@', version)
    .replace('@SHA256@', digest)
)
(out / 'PKGBUILD').write_text(recipe, encoding='utf-8')

revision = os.environ.get('GITHUB_SHA') or subprocess.check_output(
    ['git', 'rev-parse', 'HEAD'], cwd=root, text=True
).strip()
baseline = json.loads((root / 'vcpkg.json').read_text(encoding='utf-8'))['builtin-baseline']
if os.environ.get('GITHUB_ACTIONS') == 'true':
    provenance = {
        'application': 'com.cyberfracture.aeris',
        'version': version,
        'revision': revision,
        'run': (
            os.environ.get('GITHUB_SERVER_URL', '')
            + '/'
            + os.environ.get('GITHUB_REPOSITORY', '')
            + '/actions/runs/'
            + os.environ.get('GITHUB_RUN_ID', '')
        ),
        'publication': ref.startswith('refs/tags/'),
        'vcpkgBaseline': baseline,
    }
else:
    provenance = {
        'application': 'com.cyberfracture.aeris',
        'version': version,
        'revision': revision,
        'builtLocally': True,
        'builder': 'BuildLab',
        'createdAtUtc': datetime.datetime.now(datetime.timezone.utc).isoformat(),
        'publication': True,
        'vcpkgBaseline': baseline,
        'limitations': [
            'Unsigned local BuildLab build; no GitHub Actions attestation',
            'Windows ARM64 package was cross-compiled and PE/ARM64X-audited with NSIS install/uninstall checks on Windows x64 without ARM64 hardware execution',
            'macOS universal DMG was built and tested natively on Apple Silicon (arm64 ctest and mounted DMG smoke test); the x86_64 slice was cross-compiled and Mach-O/rpath-audited without Intel hardware execution',
        ],
    }

(out / 'build-provenance.json').write_text(json.dumps(provenance, indent=2) + '\n', encoding='utf-8')
checksums = ''.join(
    hashlib.sha256(p.read_bytes()).hexdigest() + '  ' + p.name + '\n'
    for p in sorted(out.iterdir())
    if p.is_file() and p.name != 'SHA256SUMS'
)
(out / 'SHA256SUMS').write_text(checksums, encoding='utf-8')
