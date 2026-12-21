#!/usr/bin/env bash
# Render all nine scenes headlessly with synthetic accounts and a fixed clock.
set -euo pipefail
build=${1:-build-linux}
output=${2:-docs/screenshots}
if [[ -f "$build/brands.pak" ]]; then
  export AERIS_BRANDS_PAK="$build/brands.pak"
fi
exec "$build/aeris" --capture-gallery "$output"
