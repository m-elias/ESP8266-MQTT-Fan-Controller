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

## MQTT topics (as the old sketch, plus the modes Node-RED used to run)
Under `farm/fans/<id>/` (broker, user, password, prefix and ID are on the Settings page; the ID is case-sensitive):
- `cmd/{run,speed,pwm,pwmtype,pwmmax,ondelay,reboot}` and `cmd2/{mode,triggertemp,dryingspdfactor,minspddrying,maxspddrying}`
- `state/...` for each of those, plus `state/{power,kw,rssi}`
- `msg/{msg,id}` (will on `msg/msg`: `Not connected!`)

`farm/fans/allfans/cmd/...` and `cmd2/...` are copied by every fan to its own topics.

## Automatic modes (`cmd2/mode`)
0 manual, 1 warming (run while it's warmer outside than the trigger), 2 cooling (run while it's colder), 3 drying (sets
the speed only). The fan decides, from the outdoor readings on two MQTT topics (Settings > Automatic modes). With no
reading for 30 minutes, or no broker, it keeps doing what it was. Starting, stopping or setting the speed by hand
against the mode puts it on manual, so a stop stays a stop.

## Home Assistant
Each fan announces itself (MQTT discovery), so it appears there by itself, and an "All fans" device with it. Home
Assistant must use the same broker. A replacement board given the same ID takes the old one's place.

## Moving a fan over from the old sketch
Turn off that fan's Node-RED automation first (its `cmd2/#` and `state/run` inputs), or both will control it.
Settings Node-RED had for each fan:

| ID | Speed output | Output at 100 % | Start delay | Power reading off / per kW |
|---|---|---|---|---|
| 11kFan | Frequency | 600 | 90 s | not calibrated |
| 6500Fan | Analog | 1023 | 70 s | 0 / 193.68 |
| e4kFan | Frequency | 600 | 60 s | 12 / 200 |
| 57-3Fan | Analog | 1023 | 60 s | 15 / 89.92 |
| CnlaFan | Analog | 1023 | 30 s | 10 / 242.42 |
| 42kFan | Analog | 1023 | 70 s | 10 / 193.68 (rough) |
| 5700SmallFans, 57-2Fan, 57-7Fan | none | - | 5 s | - |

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
