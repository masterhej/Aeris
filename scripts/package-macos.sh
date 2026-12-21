#!/usr/bin/env bash
set -euo pipefail
triplet=$1
mode=${2:-}
if [[ -n "$mode" && "$mode" != --dmg && "$mode" != --cross ]]; then
  printf 'Usage: %s <triplet> [--dmg|--cross]\n' "$0" >&2
  exit 1
fi
build_dir=${BUILD_DIR:-build-release}
vcpkg_installed_dir=${VCPKG_INSTALLED_DIR:-vcpkg_installed}
app="$build_dir/aeris.app"
frameworks="$app/Contents/Frameworks"
mkdir -p "$app/Contents/Resources/licenses" release-assets
python3 scripts/normalize-dependencies.py "$build_dir/dependencies.json" "$vcpkg_installed_dir/$triplet"
cp "$build_dir/dependencies.json" "$app/Contents/Resources/dependencies.json"
cp LICENSE THIRD_PARTY_NOTICES.md "$app/Contents/Resources/"
if [[ -f "$build_dir/brands.pak" ]]; then
  cp "$build_dir/brands.pak" "$app/Contents/Resources/brands.pak"
fi
if [[ ! -f "$app/Contents/Resources/brands.pak" ]]; then
  echo "Missing $app/Contents/Resources/brands.pak" >&2
  exit 1
fi
license_args=(--vcpkg "$vcpkg_installed_dir/$triplet")
if [[ -n "${NUSKI_SOURCE_DIR:-}" && -d "${NUSKI_SOURCE_DIR}" ]]; then
  license_args+=(--nuski "$NUSKI_SOURCE_DIR")
fi
python3 scripts/licenses.py "$app/Contents/Resources/licenses" "${license_args[@]}"

# Bundle and relocate non-system Mach-O dylibs (OpenSSL, libsodium, libzip, ZXing) into Contents/Frameworks.
rm -rf "$frameworks"
mkdir -p "$frameworks"
vcpkg_lib=$(cd "$vcpkg_installed_dir/$triplet/lib" && pwd)
python3 - "$app" "$vcpkg_lib" <<'PY'
from collections import deque
from pathlib import Path
import re
import shutil
import subprocess
import sys

app = Path(sys.argv[1]).resolve()
vcpkg_lib = Path(sys.argv[2]).resolve()
executable = app / 'Contents/MacOS/aeris'
frameworks = app / 'Contents/Frameworks'
frameworks.mkdir(parents=True, exist_ok=True)
qt_re = re.compile(r'(?:^|/)(?:libqt|qt[0-9a-z_]*\.framework|libqt[0-9]*keychain)', re.IGNORECASE)


def list_rpaths(binary: Path) -> list[str]:
    lines = subprocess.check_output(['otool', '-l', str(binary)], text=True).splitlines()
    found = []
    for idx, line in enumerate(lines):
        if line.strip() == 'cmd LC_RPATH':
            for entry in lines[idx + 1:idx + 4]:
                if entry.strip().startswith('path '):
                    found.append(entry.strip()[5:].split(' (offset ')[0])
    return found


def sanitize_rpaths(binary: Path, required: list[str]) -> None:
    for rpath in list_rpaths(binary):
        if not rpath.startswith('@'):
            subprocess.run(['install_name_tool', '-delete_rpath', rpath, str(binary)], check=True)
    current = list_rpaths(binary)
    for value in required:
        if value not in current:
            subprocess.run(['install_name_tool', '-add_rpath', value, str(binary)], check=True)
            current.append(value)


def resolve_dep(dep: str, loader: Path) -> Path | None:
    name = Path(dep).name
    if dep.startswith('@rpath/'):
        rel = dep[len('@rpath/'):]
        for cand in (frameworks / rel, vcpkg_lib / rel, loader.parent / rel, vcpkg_lib / name):
            if cand.exists():
                return cand
        return None
    if dep.startswith('@loader_path/'):
        rel = dep[len('@loader_path/'):]
        for cand in (loader.parent / rel, frameworks / name, vcpkg_lib / name):
            if cand.exists():
                return cand
        return None
    if dep.startswith('@executable_path/'):
        rel = dep[len('@executable_path/'):]
        for cand in (executable.parent / rel, frameworks / name, vcpkg_lib / name):
            if cand.exists():
                return cand
        return None
    cand = Path(dep)
    if cand.exists():
        return cand
    vcpkg_cand = vcpkg_lib / name
    return vcpkg_cand if vcpkg_cand.exists() else None


sanitize_rpaths(executable, ['@executable_path/../Frameworks'])

queue: deque[Path] = deque([executable])
visited: set[Path] = set()
while queue:
    binary = queue.popleft()
    if binary in visited:
        continue
    visited.add(binary)
    lines = subprocess.check_output(['otool', '-L', str(binary)], text=True).splitlines()
    start = 2 if binary != executable else 1
    for line in lines[start:]:
        if line.endswith(':'):
            continue
        dep = line.strip().split(' (')[0]
        if dep.startswith(('/System/', '/usr/lib/')):
            continue
        if qt_re.search(dep):
            raise SystemExit(f'Unexpected Qt linkage in {binary}: {dep}')
        dst_name = Path(dep).name
        dst = frameworks / dst_name
        if not dst.exists():
            src = resolve_dep(dep, binary)
            if src is None:
                raise SystemExit(f'Could not locate dependency {dep} referenced by {binary}')
            shutil.copy2(src.resolve(), dst)
            dst.chmod(0o755)
            subprocess.run(['install_name_tool', '-id', f'@rpath/{dst_name}', str(dst)], check=True)
            sanitize_rpaths(dst, ['@loader_path'])
        if dep != f'@rpath/{dst_name}':
            subprocess.run(['install_name_tool', '-change', dep, f'@rpath/{dst_name}', str(binary)], check=True)
        if dst not in visited:
            queue.append(dst)
PY

codesign --force --deep --sign - "$app"
# Every non-system dylib must now resolve inside the relocatable bundle.
expected_arch=x86_64
if [[ "$triplet" == arm64-* ]]; then
  expected_arch=arm64
fi
python3 scripts/audit-macos.py "$app" --arch "$expected_arch"
smoke_bundle() {
  local bundle=$1
  env -u DYLD_LIBRARY_PATH -u DYLD_FRAMEWORK_PATH \
    -u DYLD_FALLBACK_LIBRARY_PATH -u DYLD_FALLBACK_FRAMEWORK_PATH \
    PATH=/usr/bin:/bin:/usr/sbin:/sbin \
    "$bundle/Contents/MacOS/aeris" --smoke-test
}
if [[ "$mode" != --cross ]]; then
  smoke_bundle "$app"
fi
tar -czf "release-assets/aeris_${triplet}.app.tar.gz" -C "$build_dir" aeris.app
if [[ "$mode" == --dmg ]]; then
  [[ "$triplet" == x64-osx-dynamic ]] || { printf 'Local DMG requires x64-osx-dynamic\n' >&2; exit 1; }
  python3 scripts/audit-macos.py "$app" --arch x86_64
  syft "dir:$app" -o spdx-json=release-assets/aeris_macos_x64.sbom.json
  python3 scripts/complete-sbom.py release-assets/aeris_macos_x64.sbom.json --vcpkg "$vcpkg_installed_dir/$triplet" --build "$build_dir"
  python3 scripts/check-sbom.py release-assets/aeris_macos_x64.sbom.json
  dmg_stage="$build_dir/dmg"
  rm -rf "$dmg_stage"
  mkdir -p "$dmg_stage"
  ditto "$app" "$dmg_stage/Aeris.app"
  ln -sfn /Applications "$dmg_stage/Applications"
  hdiutil create -volname Aeris -srcfolder "$dmg_stage" -ov -format UDZO release-assets/aeris_macos_x64.dmg
  mount=$(mktemp -d)
  trap 'hdiutil detach "$mount" >/dev/null 2>&1 || true; rmdir "$mount"' EXIT
  hdiutil attach -nobrowse -mountpoint "$mount" release-assets/aeris_macos_x64.dmg
  codesign --verify --deep --strict "$mount/Aeris.app"
  smoke_bundle "$mount/Aeris.app"
  hdiutil detach "$mount"
  rmdir "$mount"
  trap - EXIT
fi
