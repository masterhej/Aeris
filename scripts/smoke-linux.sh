#!/usr/bin/env bash
set -euo pipefail
app=$(realpath "$1")
runtime=$(mktemp -d)
chmod 700 "$runtime"
trap 'kill "${weston_pid:-}" 2>/dev/null || true; rm -rf "$runtime"' EXIT
export XDG_DATA_HOME="$runtime/data" XDG_CONFIG_HOME="$runtime/config"
export APPIMAGE_EXTRACT_AND_RUN=1

# Verify X11/XCB backend under Xvfb (DISPLAY set, WAYLAND_DISPLAY unset).
xvfb-run -a env -u WAYLAND_DISPLAY "$app" --smoke-test

# Verify Wayland backend under headless Weston (WAYLAND_DISPLAY set, DISPLAY unset).
XDG_RUNTIME_DIR="$runtime" weston --backend=headless-backend.so --socket=aeris-smoke --idle-time=0 --use-pixman --log="$runtime/weston.log" &
weston_pid=$!
for _ in $(seq 1 50); do
  if [ -S "$runtime/aeris-smoke" ]; then break; fi
  sleep 0.1
done
test -S "$runtime/aeris-smoke"
env -u DISPLAY XDG_RUNTIME_DIR="$runtime" WAYLAND_DISPLAY=aeris-smoke "$app" --smoke-test

# Run optional headless audit when supported by this build.
help_status=0
help_output=$(env -u DISPLAY -u WAYLAND_DISPLAY "$app" --help 2>&1) || help_status=$?
if [[ $help_status -ne 0 ]]; then
  echo "smoke-linux: skipping --headless-audit (--help exited with status $help_status)" >&2
elif grep -q -- '--headless-audit' <<< "$help_output"; then
  echo "smoke-linux: running --headless-audit"
  xvfb-run -a env -u WAYLAND_DISPLAY "$app" --headless-audit
  echo "smoke-linux: --headless-audit passed"
else
  echo "smoke-linux: skipping --headless-audit (flag not advertised by --help)"
fi
