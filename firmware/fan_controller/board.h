// MQTT fan controller: the board (NodeMCU-style ESP8266 with 4 MB flash).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#define BOARD_NAME   "NodeMCU ESP8266"
#define BUTTON_PIN   0          // FLASH: hold 10 s to clear the admin password, 30 s to erase everything
#define WEBUI_BUTTON_NAME "FLASH"
#define FAN_HAS_SPEED 1         // has the PWM / frequency output

// Defaults for the pins (all can be changed on the Settings page); these match the old sketch.
#define FAN_DEFAULT_RELAY_PIN   12   // D6
#define FAN_DEFAULT_RELAY_HIGH  1    // 1 = High switches the relay on
#define FAN_DEFAULT_PWM_PIN     13   // D7
#define FAN_DEFAULT_PWM_HIGH    1    // analog mode: 1 = High is on
// The two LEDs on the board (both light when the pin is Low).
#define FAN_STATUS_LED_PIN      16   // D0, red: flips every 2 s
#define FAN_CMD_LED_PIN         2    // D4, blue: on while the fan is commanded to run
