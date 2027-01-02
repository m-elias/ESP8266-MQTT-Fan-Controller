// MQTT fan controller: the boards. scripts/build.sh picks one (-DBOARD_...); without a choice
// it's the NodeMCU.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// FAN_PINS: the GPIOs that may drive the relay or the speed output (settings::validPin()).
// FAN_FIXED_WIRING 1: the relay is part of the board, so its pin and direction aren't settings, and it
// is switched off the moment the board starts. Pins a board doesn't have are -1.

#if defined(BOARD_SONOFF_POW)          // Sonoff POW, 1 MB: relay only
#define BOARD_NAME   "Sonoff POW"
#define BUTTON_PIN   0                 // its button: hold 10 s to clear the admin password, 30 s to erase everything
#define WEBUI_BUTTON_NAME "front"
#define FAN_HAS_SPEED           0
#define FAN_FIXED_WIRING        1
#define FAN_PINS                { 12 }
#define FAN_DEFAULT_RELAY_PIN   12
#define FAN_DEFAULT_PWM_PIN     255
#define FAN_DEFAULT_ONDELAY     5
#define FAN_STATUS_LED_PIN      15     // flips every 2 s
#define FAN_CMD_LED_PIN         -1

#elif defined(BOARD_ESP01_RELAY)       // ESP-01 on a relay board, 1 MB: relay only, no button
#define BOARD_NAME   "ESP-01 relay"
#define BUTTON_PIN   -1
#define FAN_HAS_SPEED           0
#define FAN_FIXED_WIRING        1
#define FAN_PINS                { 0 }
#define FAN_DEFAULT_RELAY_PIN   0      // pulled High while the board starts, which is "on" here
#define FAN_DEFAULT_PWM_PIN     255
#define FAN_DEFAULT_ONDELAY     5
#define FAN_STATUS_LED_PIN      -1
#define FAN_CMD_LED_PIN         -1

#else                                  // NodeMCU style, 4 MB: relay and speed output
#define BOARD_NAME   "NodeMCU ESP8266"
#define BUTTON_PIN   0                 // FLASH: hold 10 s to clear the admin password, 30 s to erase everything
#define WEBUI_BUTTON_NAME "FLASH"
#define FAN_HAS_SPEED           1      // has the PWM / frequency output
#define FAN_FIXED_WIRING        0
// 0 is the FLASH button, 2 and 16 are the board's LEDs, 1 and 3 the serial port
#define FAN_PINS                { 4, 5, 12, 13, 14, 15 }
#define FAN_DEFAULT_RELAY_PIN   12     // D6
#define FAN_DEFAULT_PWM_PIN     13     // D7
#define FAN_DEFAULT_ONDELAY     60
#define FAN_STATUS_LED_PIN      16     // D0, red (on when Low): flips every 2 s
#define FAN_CMD_LED_PIN         2      // D4, blue (on when Low): on while the fan is commanded to run
#endif

#define FAN_DEFAULT_RELAY_HIGH  1      // 1 = High switches the relay on
#define FAN_DEFAULT_PWM_HIGH    1      // analog mode: 1 = High is on
