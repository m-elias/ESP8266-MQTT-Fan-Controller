#!/usr/bin/env bash
# MQTT fan controller build helper
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Usage: scripts/build.sh [version] [nodemcu|sonoffpow|esp01 ...]     (no board = all)
# Output in build/ (an update over the web page keeps the settings):
#   fan_controller-<version>-ota.bin              NodeMCU (4 MB, 2 MB file system): by USB at 0x0, or the web page
#   fan_controller-<board>-<version>-usb.bin      1 MB boards: the first flash, by USB at 0x0
#   fan_controller-<board>-<version>-ota.bin      1 MB boards: the web page only (compressed)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
VERSION="${1:-$(git -C "$ROOT" describe --tags --always --dirty 2>/dev/null || echo dev)}"
case "$VERSION" in [0-9]*) VERSION="v$VERSION" ;; esac
shift || true
[ $# -gt 0 ] || set -- nodemcu sonoffpow esp01
SKETCH="$ROOT/firmware/fan_controller"
PY=python3; python3 -c '' 2>/dev/null || PY=python      # Windows: "python3" may only open the Store
mkdir -p "$ROOT/build"
for BOARD in "$@"; do
  case "$BOARD" in
    nodemcu)   FQBN="esp8266:esp8266:nodemcuv2:eesz=4M2M"; DEF="" ;  MARKER="MQTTFANCTL-FW" ;;
    sonoffpow) FQBN="esp8266:esp8266:generic:eesz=1M64";   DEF="-DBOARD_SONOFF_POW=1";  MARKER="MQTTFANCTL.POW-FW" ;;
    esp01)     FQBN="esp8266:esp8266:generic:eesz=1M64";   DEF="-DBOARD_ESP01_RELAY=1"; MARKER="MQTTFANCTL.ESP01-FW" ;;
    *) echo "unknown board $BOARD" >&2; exit 1 ;;
  esac
  echo "== $BOARD"
  arduino-cli compile --fqbn "$FQBN" \
    --build-property "compiler.cpp.extra_flags=-DFW_VERSION=\"$VERSION\" $DEF ${EXTRA_FLAGS:-}" \
    --output-dir "$ROOT/build/out-$BOARD" "$SKETCH"
  BIN="$ROOT/build/out-$BOARD/fan_controller.ino.bin"
  # The web page refuses a .bin without "<APP_FW_MARKER>=<version>": check the linker kept it.
  if ! LC_ALL=C grep -aqF "$MARKER=$VERSION" "$BIN"; then
    echo "FAILED: the firmware has no \"$MARKER=$VERSION\" version marker (the web page would refuse it)" >&2
    exit 1
  fi
  if [ "$BOARD" = nodemcu ]; then
    cp "$BIN" "$ROOT/build/fan_controller-$VERSION-ota.bin"
    echo "built build/fan_controller-$VERSION-ota.bin (version marker checked)"
  else
    OUT="$ROOT/build/fan_controller-$BOARD-$VERSION"
    cp "$BIN" "$OUT-usb.bin"
    "$PY" "$SKETCH/src/webui/tools/pack_ota.py" "$BIN" "$OUT-ota.bin" "$MARKER=$VERSION"
    echo "built ${OUT#"$ROOT"/}-usb.bin and -ota.bin (version marker checked)"
  fi
done
