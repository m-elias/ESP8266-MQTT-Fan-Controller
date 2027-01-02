# ESP8266 MQTT Fan Controller

Controls a grain-bin aeration fan (a relay plus a speed output for an inverter) over MQTT, on a
NodeMCU-style ESP8266 with 4 MB flash; or a relay alone, on a Sonoff POW or an ESP-01 relay board (1 MB). The network, sign-in, firmware updates and log come from the shared
[esp-webui-core](https://github.com/m-elias/esp-webui-core) (`esp8266-plain` branch, in `firmware/fan_controller/src/webui`), without its page.

**Status: in test on one bench board (test-11 ran 5 days without a restart). Home Assistant and the automatic modes
(test-14) not yet run on a device.**

## The rule that matters
Outputs are switched off once, at power-on. After that only a command changes them. Losing Wi-Fi or
the broker never stops, starts or restarts the fan; the retry is non-blocking. A restart of the board
itself (a firmware update, a crash, the recovery restarts below) doesn't stop it either: what the fan
was doing is kept in RTC memory, and the relay's output stays driven through the restart. At start-up the
firmware checks the chip's registers for that: if the output was let go even for a moment (the reset button,
the hardware watchdog), it counts as a stop, and the fan starts again after the full start delay. The log
says which it was. After a power failure a fan
that was running starts again at its last speed once the start delay is over, with or without Wi-Fi and
the broker. If the broker answers first, the command it kept (`cmd/run`, retained) decides, so a stop sent
while the power was off holds; if it answers later, that stop is applied then. With `config/resume` = `0` the
fan stays off until the broker's command arrives.

The start delay counts from power-on, or from when a running fan is switched off: in full at full speed, less at lower
speeds. It goes by the highest speed within the last start delay, so slowing a fan just before stopping it doesn't shorten it.
A fan that has been off for longer than that starts at once.

## Set-up
Wi-Fi and the broker are built in: copy `firmware/fan_controller/secrets.example.h` to `secrets.h`
(not committed) and fill it in. Each unit's ID comes from the end of its MAC (`fan-3b02`): its MQTT
client ID and `fan-3b02.local`. It announces itself (retained) on `farm/fans/dev/3b02/info`; publish
its name, retained, to `farm/fans/dev/3b02/name` (e.g. `barn-east`) and it uses `farm/fans/barn-east/...`
from then on (saved in flash; no restart). Two units given one name log a warning.

A new name leaves nothing behind. The unit writes its settings and the fan's run and speed commands under the new name,
then removes every retained message under the old one (also the device ID's, for a unit's first name); the fan itself
is not touched. A unit without a name that gets one already in use on the broker (a replaced board) takes over
the settings kept there instead, and removes the old unit's `dev/<mac>` entries and Home Assistant device.
What is still to do is kept in flash, so after a power cut it goes on at the next connection. It only removes topics
whose retained `owner` is the unit itself, and if the new name is in use by a unit that is on, it writes nothing there
but its state, and warns. `make -C tests/host rename` tries all this, and the inverter connection, against a test broker.

## MQTT topics
`farm/fans/<name>/cmd/{run,speed,pwm,pwmmax,ondelay,webui}`, `.../state/{run,speed,pwm,pwmtype,pwmmax,ondelay,power,config,webui}`,
`.../cmd/reboot` (`1`, unretained), `.../cmd2/{mode,triggertemp,dryingspdfactor,minspddrying,maxspddrying}` with a `state/...` for each,
`.../state/{kw,rssi,inverter}`, `.../msg/{msg,id}` (will: `Not connected!`).
The old sketch's `farm/fans/allfans/...` topics are ignored.
Fan settings, retained: `.../config/{wiring,nocontact,resume,kwzero,kwdiv,ha,temptopic,humtopic}` (`wiring`: below).
`.../cmd/webui`: `1` turns the web page on, `0` off. Send it unretained.

## Inverter connection (`config/wiring`)
One choice, in Home Assistant, on the web page or over MQTT, sets the pins, their direction and the kind of speed signal.

| | Run | Speed | Output at 100 % |
|---|---|---|---|
| 0 | not chosen | | |
| 1 | D6, on when High | D7, pulses | 600 (1200 Hz, 60 Hz at the inverter) |
| 2 | D6, on when High | D7, analog (PWM) | 1023 |
| 3 | D5, on when **Low** | D6, pulses | 600 |
| 4 | Modbus over RS485, below | | 1023 (the inverter's maximum frequency) |

Until one is chosen every pin stays an input and run commands do nothing. A change is refused while the fan runs or waits to start.
Otherwise the board restarts with the new one, always stopped and on manual: what the broker kept for the old one is replaced, so a change
never starts a fan. The choice belongs to the board: one kept on the broker is only taken by a board that has none
(a replacement, which then also comes up stopped). A board from before test-30 keeps the pins it had set, if they are in this list.
New ones go at the end of `wiring.h`.

### Modbus: CNWeiken WK600D, ZUKED HE100/200
Not yet run on a real inverter. A 3.3 V RS485 module (MAX3485 or alike, with DE/RE pins or automatic direction):

| NodeMCU | Module | Inverter |
|---|---|---|
| D4 | DI (TXD) | |
| D7 | RO (RXD) | |
| D5 | DE and RE together, if it has them | |
| 3V3, GND | VCC, GND | ground (DCOM / GND) |
| | A, B | A (A+), B (B-) |

Power the board from its own USB supply, not from the inverter. On the inverter set P0-02 = 2 and P0-03 = 9 (commands and speed over the
link, with the fan stopped), and P0-10 and P0-12 = the motor's 60 Hz: 100 % speed is P0-10. To run it by hand at its panel again, put P0-02 back to 0 and P0-03 to what it was;
its other communication settings stay as from the factory (PD-00 = 5: 9600 baud, PD-02 = 1: address). The USB serial log stops while Modbus is in use; the web page has it.

The inverter itself says whether the fan runs, so a restart or power cut of the board neither stops nor starts it. `config/nocontact`
("Stop without contact after", 60 s; 10 to 60, 0 = never) makes the inverter stop by itself when the board or the cable fails; the board sets it each time
the inverter has been off. Losing Wi-Fi or the broker doesn't count: the board keeps talking to it.
After that stop, and after a power failure at the inverter, the fan starts again once the start delay is over. Stopped with the
STOP key, or by any other fault, it stays stopped until someone runs it again (at most 3 restarts an hour after undervoltage or lost contact). A STOP pressed while
the cable is off can't be told from a power failure: **switch the power off before working on a fan.**
`state/inverter` has `link`, `hz`, `amps`, `volts`, `fault`, `err`; `state/kw` the inverter's power.

## Automatic modes (`cmd2/mode`)
0 manual, 1 warming (run while it's warmer outside than the trigger), 2 cooling (run while it's colder), 3 drying (sets
the speed only). The fan decides, from the outdoor readings on two MQTT topics (`config/temptopic` and `config/humtopic`; by default
`weather/ecowitt900/tempOutC` and `weather/ecowitt900/humidityOut`). With no
reading for 30 minutes, or no broker, it keeps doing what it was. Starting, stopping or setting the speed by hand
against the mode puts it on manual, so a stop stays a stop.

## Home Assistant
Each fan announces itself (MQTT discovery), so it appears there by itself about 5 seconds after it connects. Home Assistant must use the same broker. It knows a unit by the end of its MAC: "Name in topics" on
the device's page gives it its name (the same retained `dev/<3b02>/name`) and it stays the same device. A replacement
board is a new device there; switch the old board off, give the new one its name, and it takes over its topics and settings. "Inverter connection" is there too. `config/ha` = `0` takes the fan out of Home Assistant.

### Dashboard that lists the fans by itself
`homeassistant/farm-fans.js` makes a page with each fan's everyday settings; a new fan shows up by itself. In Home
Assistant's Terminal: `mkdir -p /config/www && wget -O /config/www/farm-fans.js <raw address of that file>` (restart Home
Assistant if `www` is new). Then Settings > Dashboards > menu > Resources > add `/local/farm-fans.js?v=1` as a JavaScript module
(raise the number when the file changes), reload the page, and Add dashboard > Farm fans. Set-up options stay on the
fan's device page, which its heading on the dashboard opens.

## Moving a fan over from the old sketch
Turn off that fan's Node-RED automation first (its `cmd2/#` and `state/run` inputs), or both will control it.

**Choose the inverter connection first, on the bench, with the board not connected to the fan.** Check with a meter that
the run output is off with the fan off, and only then connect it. Then give the unit the fan's name: that brings its
kept commands along, `cmd/run` too, so if that says `1`, the fan starts once the start delay is over. (The other way round,
name first, it comes up stopped.) The Sonoff POW and ESP-01 have nothing to choose.

| ID | Board | Run | Speed |
|---|---|---|---|
| 11kFan, 6500Fan, 57-3Fan | NodeMCU | D6, on when High | D7 |
| e4kFan | NodeMCU | D5, on when Low | D6 |
| 5700SmallFans | Sonoff POW | on the board (GPIO 12) | none |
| 57-2Fan | ESP-01 relay | on the board (GPIO 0) | none |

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

## The web page
One plain page at `http://fan-3b02.local/` (admin password): status, the log, firmware upload, and
overrides for Wi-Fi (with a scan), the broker and the name (each with a way back to the built-in one). The server
runs until set-up is done, for 10 minutes after start-up, while the setup hotspot is open, when the
broker has been gone 2 minutes, after `cmd/webui` = `1`, and for 30 minutes after each visit; otherwise
it's off and its memory free.

## Setup hotspot and recovery
No Wi-Fi for 1 minute after start-up or after saving a network, or a working connection gone for 5 minutes: hotspot `FanCtl-3B02` (open; `FAN_HOTSPOT_PASS` gives it a WPA2 password),
802.11g, with the same page; it closes once the unit rejoins. The board restarts itself if its biggest
free memory block stays under 4 KB for a minute (at most once an hour, with its reason in the log and the
restart record). It never restarts for lost Wi-Fi or a lost broker: it keeps trying to rejoin.

## Build
`scripts/build.sh [version] [nodemcu|sonoffpow|esp01]` (no board = all three; needs arduino-cli with the ESP8266 core 3.1.2,
python3 and the libraries in `scripts/libraries.txt`); CI builds every push. First flash by USB at `0x0`; later updates from the web page. There is no rollback on an ESP8266:
a bad build needs a USB re-flash. `make -C tests/host` runs the fan-rule tests.

| Board | First flash (USB) | Web page |
|---|---|---|
| NodeMCU style, 4 MB | `fan_controller-<version>-ota.bin` | the same file |
| Sonoff POW, 1 MB | `fan_controller-sonoffpow-<version>-usb.bin` | `...-ota.bin` |
| ESP-01 relay, 1 MB | `fan_controller-esp01-<version>-usb.bin` | `...-ota.bin` |

The 1 MB boards' `-ota.bin` is compressed (the boot loader unpacks it), which is what leaves room for an update.
The build stops if it wouldn't. A board refuses another board's file.

**Flashing a Sonoff POW: never with mains connected.** Its serial pins are live with mains on. Unplug it completely and
power it from the 3.3 V USB adapter only.
