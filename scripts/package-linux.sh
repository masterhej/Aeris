#!/usr/bin/env bash
set -euo pipefail
build=${1:-build-release}
out=${2:-release-assets}
arch=$(uname -m)
case "$arch" in x86_64) artifact_arch=amd64;; aarch64) artifact_arch=arm64;; *) exit 2;; esac
mkdir -p "$out"
appdir="$build/AppDir"
rm -rf "$appdir"
DESTDIR="$PWD/$appdir" cmake --install "$build" --prefix /usr
if [[ ! -f "$appdir/usr/share/aeris/brands.pak" ]]; then
  echo "Missing $appdir/usr/share/aeris/brands.pak" >&2
  exit 1
fi
assert_no_qt_deps() {
  local binary=$1
  local context=$2
  local needed
  needed=$(readelf -d "$binary")
  if [[ -z "$needed" ]]; then
    echo "Failed to inspect dynamic dependencies for $binary ($context)" >&2
    exit 1
  fi
  if grep -qi 'libQt' <<< "$needed"; then
    echo "Unexpected Qt shared library dependency in $binary ($context)" >&2
    grep -i 'libQt' <<< "$needed" >&2 || true
    exit 1
  fi
}
assert_no_qt_deps "$appdir/usr/bin/aeris" "after install"
license_args=()
sbom_args=(--build "$build")
if [[ -n "${VCPKG_DIR:-}" ]]; then
  python3 scripts/normalize-dependencies.py "$build/dependencies.json" "$VCPKG_DIR"
  cp "$build/dependencies.json" "$appdir/usr/share/aeris/dependencies.json"
  license_args+=(--vcpkg "$VCPKG_DIR")
  sbom_args+=(--vcpkg "$VCPKG_DIR")
else
  cp "$build/dependencies.json" "$appdir/usr/share/aeris/dependencies.json"
fi
if [[ -n "${NUSKI_SOURCE_DIR:-}" && -d "${NUSKI_SOURCE_DIR}" ]]; then
  license_args+=(--nuski "$NUSKI_SOURCE_DIR")
fi
python3 scripts/licenses.py "$appdir/usr/share/aeris/licenses" ${license_args[@]+"${license_args[@]}"}
export OUTPUT="$PWD/$out/aeris_linux_${artifact_arch}.AppImage"
export APPIMAGE_EXTRACT_AND_RUN=1
"${LINUXDEPLOY:?set LINUXDEPLOY}" --appdir "$appdir" --output appimage
if [[ ! -f "$appdir/usr/share/aeris/brands.pak" ]]; then
  echo "brands.pak missing after linuxdeploy: $appdir/usr/share/aeris/brands.pak" >&2
  exit 1
fi
assert_no_qt_deps "$appdir/usr/bin/aeris" "after linuxdeploy"
syft "dir:$appdir" -o "spdx-json=$out/aeris_linux_${artifact_arch}.sbom.json"
python3 scripts/complete-sbom.py "$out/aeris_linux_${artifact_arch}.sbom.json" "${sbom_args[@]}"
python3 scripts/check-sbom.py "$out/aeris_linux_${artifact_arch}.sbom.json"
