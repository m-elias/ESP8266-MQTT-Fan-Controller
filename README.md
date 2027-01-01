# ESP8266 MQTT Fan Controller

Controls a grain-bin aeration fan (a relay plus a speed output for an inverter) over MQTT, on a
NodeMCU-style ESP8266 with 4 MB flash. The network, sign-in, firmware updates and log come from the shared
[esp-webui-core](https://github.com/m-elias/esp-webui-core) (`esp8266` branch, in `firmware/fan_controller/src/webui`), without its pages.

**Status: compiles in CI; not yet run on a device.**

## The rule that matters
Outputs are switched off once, at power-on. After that only a command changes them. Losing Wi-Fi or
the broker never stops, starts or restarts the fan; the retry is non-blocking. A restart of the board
itself (a firmware update, a crash, the recovery restarts below) doesn't stop it either: what the fan
was doing is kept in RTC memory and the relay stays on through the restart. After a power failure the
fan stays off until the broker sends its retained `cmd/run` and `cmd/speed` (and the relay waits the
start delay); optional `config/resume` carries on with the last state if MQTT hasn't connected after
`config/after` seconds.

## Set-up
Wi-Fi and the broker are built in: copy `firmware/fan_controller/secrets.example.h` to `secrets.h`
(not committed) and fill it in. Each unit's ID comes from the end of its MAC (`fan-3b02`): its MQTT
client ID and `fan-3b02.local`. It announces itself (retained) on `farm/fans/dev/3b02/info`; publish
its name, retained, to `farm/fans/dev/3b02/name` (e.g. `barn-east`) and it uses `farm/fans/barn-east/...`
from then on (saved in flash; no restart). Two units given one name log a warning.

## MQTT topics
`farm/fans/<name>/cmd/{run,speed,pwm,pwmtype,pwmmax,ondelay,webui}`, `.../state/{run,speed,pwm,pwmtype,pwmmax,ondelay,power,config,webui}`,
`.../msg/{msg,id}` (will: `Not connected!`), and `farm/fans/allfans/cmd/#` is copied to each fan's own topic.
Fan settings, retained: `.../config/{rpin,rhigh,ppin,phigh,pwmtype,pwmmax,ondelay,resume,after}` (a pin change restarts).
`.../cmd/webui`: `1` turns the web page on, `0` off. Send it unretained; `allfans/cmd/webui` is passed on
to each fan unretained too.

## The web page
One plain page at `http://fan-3b02.local/` (admin password): status, the log, firmware upload, and
overrides for Wi-Fi, the broker and the name (each with a way back to the built-in one). The server
runs until set-up is done, for 10 minutes after start-up, while the setup hotspot is open, when the
broker has been gone 2 minutes, after `cmd/webui` = `1`, and for 30 minutes after each visit; otherwise
it's off and its memory free.

## Setup hotspot and recovery
Wi-Fi gone for 5 minutes: hotspot `FanCtl-3B02` (WPA2, password `fanctl-3b02`, or `FAN_HOTSPOT_PASS`),
802.11g, with the same page; it closes once the unit rejoins. The board restarts itself if its biggest
free memory block stays under 4 KB for a minute, or Wi-Fi has been gone an hour with nobody on the
hotspot; at most once an hour, each with its reason in the log and the restart record.

## Build
`scripts/build.sh [version]` (needs arduino-cli with the ESP8266 core 3.1.2 and the libraries in `scripts/libraries.txt`);
CI builds every push. First flash by USB; later updates from the Update page. There is no rollback on an ESP8266:
a bad build needs a USB re-flash. `make -C tests/host` runs the fan-rule tests.

## Not supported
1 MB boards (Sonoff POW, ESP-01 relay): no room for the web UI plus a firmware update. Keep those on the old sketch.
