#!/usr/bin/env bash
# MQTT fan controller build helper
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Usage: scripts/build.sh [version] [nodemcu|sonoffpow|esp01 ...]     (no board = all)
# Output in build/:
#   fan_controller-<version>-ota.bin              NodeMCU (4 MB): by USB at 0x0, or the Update page
#   fan_controller-<board>-<version>-usb.bin      1 MB boards: the first flash, by USB at 0x0
#   fan_controller-<board>-<version>-ota.bin      1 MB boards: the Update page only (compressed)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
VERSION="${1:-$(git -C "$ROOT" describe --tags --always --dirty 2>/dev/null || echo dev)}"
case "$VERSION" in [0-9]*) VERSION="v$VERSION" ;; esac
shift || true
[ $# -gt 0 ] || set -- nodemcu sonoffpow esp01
SKETCH="$ROOT/firmware/fan_controller"
trap 'rm -f "$SKETCH/pages_gz.h"' EXIT
mkdir -p "$ROOT/build"
for BOARD in "$@"; do
  case "$BOARD" in
    nodemcu)   FQBN="esp8266:esp8266:nodemcuv2:eesz=4M2M"; DEF=""; MARK="" ;;
    sonoffpow) FQBN="esp8266:esp8266:generic:eesz=1M64";   DEF="-DBOARD_SONOFF_POW=1";  MARK="MQTTFANCTL.POW-FW" ;;
    esp01)     FQBN="esp8266:esp8266:generic:eesz=1M64";   DEF="-DBOARD_ESP01_RELAY=1"; MARK="MQTTFANCTL.ESP01-FW" ;;
    *) echo "unknown board $BOARD"; exit 1 ;;
  esac
  echo "== $BOARD"
  python3 "$SKETCH/src/webui/tools/gzip_pages.py" "$SKETCH" "-DFW_VERSION=\"$VERSION\"" ${DEF:+$DEF} \
    web_pages.h:STATUS_PAGE,SETTINGS_PAGE
  arduino-cli compile --fqbn "$FQBN" \
    --build-property "compiler.cpp.extra_flags=-DFW_VERSION=\"$VERSION\" $DEF ${EXTRA_FLAGS:-}" \
    --output-dir "$ROOT/build/out-$BOARD" "$SKETCH"
  BIN="$ROOT/build/out-$BOARD/fan_controller.ino.bin"
  if [ "$BOARD" = nodemcu ]; then
    cp "$BIN" "$ROOT/build/fan_controller-$VERSION-ota.bin"
    echo "built build/fan_controller-$VERSION-ota.bin"
  else
    OUT="$ROOT/build/fan_controller-$BOARD-$VERSION"
    cp "$BIN" "$OUT-usb.bin"
    python3 "$ROOT/scripts/pack_ota.py" "$BIN" "$OUT-ota.bin" "$MARK=$VERSION"
    echo "built ${OUT#"$ROOT"/}-usb.bin and -ota.bin"
  fi
done
