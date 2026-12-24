# ESP8266 MQTT Fan Controller

Controls a grain-bin aeration fan (a relay plus a speed output for an inverter) over MQTT, on a
NodeMCU-style ESP8266 with 4 MB flash. Set-up, Wi-Fi, settings and firmware updates are a web page
(the shared [esp-webui-core](https://github.com/m-elias/esp-webui-core), `esp8266` branch, in `firmware/fan_controller/src/webui`).

**Status: compiles in CI; not yet run on a device.**

## The rule that matters
Outputs are switched off once, at power-on. After that only a command changes them. Losing Wi-Fi or
the broker never stops, starts or restarts the fan; the retry is non-blocking. After a power failure
the fan stays off until the broker connects and sends its retained `cmd/run` and `cmd/speed`
(and the relay waits the start delay). Optional, per device (Settings > Fan): carry on with the last
state if MQTT hasn't connected after N seconds. Off by default.

## MQTT topics (unchanged from the old sketch)
`farm/fans/<id>/cmd/{run,speed,pwm,pwmtype,pwmmax,ondelay}`, `.../state/{run,speed,pwm,pwmtype,pwmmax,ondelay,power}`,
`.../msg/{msg,id}` (will: `Not connected!`), and `farm/fans/allfans/cmd/#` is copied to each fan's own topic.
The broker, user, password, prefix and ID are set on the Settings page (the ID is case-sensitive).

## Build
`scripts/build.sh [version] [nodemcu|sonoffpow|esp01]` (needs arduino-cli with the ESP8266 core 3.1.2 and the
libraries in `scripts/libraries.txt`; no board = all). First flash by USB at `0x0`; later updates from the
Update page. There is no rollback on an ESP8266: a bad build needs a USB re-flash. `make -C tests/host` runs
the fan-rule tests.

| Board | First flash (USB) | Update page |
|---|---|---|
| NodeMCU style, 4 MB | `fan_controller-<version>-ota.bin` | the same file |
| Sonoff POW, 1 MB (relay only) | `fan_controller-sonoffpow-<version>-usb.bin` | `...-ota.bin` |
| ESP-01 relay, 1 MB (relay only) | `fan_controller-esp01-<version>-usb.bin` | `...-ota.bin` |

The build packs the web pages compressed, and the 1 MB boards' `-ota.bin` is compressed too (the boot loader
unpacks it): that is what leaves room for an update in 1 MB. The build stops if it wouldn't. A board refuses
another board's file.
