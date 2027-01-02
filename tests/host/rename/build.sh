#!/usr/bin/env bash
# Builds the pretend board from the real sources. Needs g++ and PubSubClient 2.8's source (PUBSUB=<its src folder>).
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")"
FW=../../../firmware/fan_controller
OUT=${1:?output folder}
mkdir -p "$OUT/s/src/webui"
if [ -z "${PUBSUB:-}" ]; then
  PUBSUB=$OUT/pubsub; mkdir -p "$PUBSUB"
  for f in cpp h; do [ -s "$PUBSUB/PubSubClient.$f" ] || curl -sfL "https://raw.githubusercontent.com/knolleary/pubsubclient/v2.8/src/PubSubClient.$f" -o "$PUBSUB/PubSubClient.$f"; done
fi
cp $FW/{mqtt,settings,automode,ha_discovery,fan,inverter}.{cpp,h} $FW/{wiring,fan_logic,web,board,app_config,secrets.example}.h board_main.cpp fake_inverter.h "$OUT/s/"
cp $FW/src/webui/{devlog,ota,restarts}.h shim/src/webui/platform.h "$OUT/s/src/webui/"
g++ -std=gnu++17 -O1 -Wall -Wno-format-truncation -Wno-format-security -I shim -I "$PUBSUB" -I "$OUT/s" '-DFW_VERSION="host"' "$OUT"/s/*.cpp "$PUBSUB/PubSubClient.cpp" -o "$OUT/board"
