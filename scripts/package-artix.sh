#!/usr/bin/env bash
# Build a native pacman package locally, without changing host packages.
# PACMAN_DISTRO selects the isolated builder: artix (default) or arch.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
source_archive=$(realpath "${1:?usage: package-artix.sh SOURCE_ARCHIVE SHA256 [OUTPUT_DIRECTORY]}")
source_sha=${2:?provide the published source archive SHA-256}
# Compare logical paths: generated directories are symlinks to station storage.
out=$(realpath -ms "${3:-release-assets}")
case "$out/" in "$root/"*) ;; *) echo 'Output must be inside the Aeris workspace' >&2; exit 2;; esac
[[ "$source_sha" =~ ^[a-f0-9]{64}$ ]]
printf '%s  %s\n' "$source_sha" "$source_archive" | sha256sum -c -
distro=${PACMAN_DISTRO:-artix}
case "$distro" in
  artix) image=${ARTIX_IMAGE:-docker.io/artixlinux/artixlinux:base-devel}; repositories='system world galaxy';;
  arch) image=${ARCH_IMAGE:-docker.io/library/archlinux:base-devel}; repositories='core extra';;
  *) echo "Unsupported PACMAN_DISTRO: $distro" >&2; exit 2;;
esac
pkgrel=$(sed -n 's/^pkgrel=//p' packaging/aur/PKGBUILD.in)
version=$(sed -n 's/^project(Aeris VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
[[ $(uname -m) == x86_64 ]] || { echo "Only $distro x86-64 has package acceptance coverage" >&2; exit 2; }
work="$root/build-$distro/$version"
mkdir -p "$work" "$out"
cp "$source_archive" "$work/aeris-v$version-source.tar.gz"
sed -e "s/@VERSION@/$version/g" -e "s/@SHA256@/$source_sha/g" packaging/aur/PKGBUILD.in > "$work/PKGBUILD"
extra_podman_args=()
if [[ -n "${NUSKI_SOURCE_DIR:-}" && -f "${NUSKI_SOURCE_DIR}/CMakeLists.txt" ]]; then
  extra_podman_args+=(-v "$(realpath "$NUSKI_SOURCE_DIR"):/nuski-src:ro" -e NUSKI_SOURCE_DIR=/nuski-src)
fi
podman pull "$image"
podman image inspect "$image" > "$work/container-image.json"
image_id=$(podman image inspect --format '{{.Id}}' "$image")
# build-$distro may be a symlink to station storage, so mount its real path.
# The Artix host's conmon lacks journald support, so use a file log driver.
podman run --rm --log-driver k8s-file --userns=keep-id --user 0 -v "$(realpath "$work"):/aeris-work" \
  ${extra_podman_args[@]+"${extra_podman_args[@]}"} \
  -e AERIS_UID="$(id -u)" -e AERIS_VERSION="$version" -e AERIS_REPOSITORIES="$repositories" \
  "$image_id" bash -euo pipefail -c '
    # Reject any image configured with nonstandard repositories.
    configured=$(pacman-conf --repo-list)
    while read -r repository; do
      case " $AERIS_REPOSITORIES " in *" $repository "*) ;; *) echo "Unexpected repository: $repository" >&2; exit 2;; esac
    done <<< "$configured"
    pacman -Syu --noconfirm --needed base-devel cmake ninja pkgconf python git \
      openssl libsodium libzip zxing-cpp
    builder=$(getent passwd "$AERIS_UID" | cut -d: -f1) || true
    if [[ -z "$builder" ]]; then
      useradd -m -u "$AERIS_UID" aeris-builder
      builder=aeris-builder
    fi
    work=/aeris-work
    runuser -u "$builder" -- bash -euo pipefail -c "cd \"$work\"; export CMAKE_BUILD_PARALLEL_LEVEL=2; makepkg --cleanbuild --force --noconfirm"
    runuser -u "$builder" -- sh -c "pacman -Q > \"$work/build-packages.txt\"; pacman-conf --repo-list > \"$work/repositories.txt\""
  ' 2>&1 | tee "$work/build.log"
mapfile -t packages < <(find "$work" -maxdepth 1 -name "aeris-$version-$pkgrel-x86_64.pkg.tar.zst" -type f)
[[ ${#packages[@]} == 1 ]] || { echo 'Expected one native package' >&2; exit 2; }
cp "${packages[0]}" "$out/"
cp "$work/PKGBUILD" "$out/PKGBUILD"
echo "Native package: $out/$(basename "${packages[0]}")"
