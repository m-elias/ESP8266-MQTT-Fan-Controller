#!/usr/bin/env bash
# MQTT fan controller build helper
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Usage: scripts/build.sh [version]
# Output: build/fan_controller-<version>-ota.bin  (app only: the Update page / over the network; keeps settings)
# 4 MB board with a 2 MB file system (RobotDyn NodeM / NodeMCU): one app area of 1 MB and room for the update.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
VERSION="${1:-$(git -C "$ROOT" describe --tags --always --dirty 2>/dev/null || echo dev)}"
case "$VERSION" in [0-9]*) VERSION="v$VERSION" ;; esac
FQBN="esp8266:esp8266:nodemcuv2:eesz=4M2M"
mkdir -p "$ROOT/build"
arduino-cli compile --fqbn "$FQBN" \
  --build-property "compiler.cpp.extra_flags=-DFW_VERSION=\"$VERSION\" ${EXTRA_FLAGS:-}" \
  --output-dir "$ROOT/build/out" "$ROOT/firmware/fan_controller"
# The Update page refuses a .bin without "<APP_FW_MARKER>=<version>": check the linker kept it.
MARKER=$(sed -n 's/^#define APP_FW_MARKER *"\([^"]*\)".*/\1/p' "$ROOT/firmware/fan_controller/app_config.h")
if ! LC_ALL=C grep -aqF "$MARKER=$VERSION" "$ROOT/build/out/fan_controller.ino.bin"; then
  echo "FAILED: the firmware has no \"$MARKER=$VERSION\" version marker (the Update page would refuse it)" >&2
  exit 1
fi
cp "$ROOT/build/out/fan_controller.ino.bin" "$ROOT/build/fan_controller-$VERSION-ota.bin"
echo "built build/fan_controller-$VERSION-ota.bin (version marker checked)"
