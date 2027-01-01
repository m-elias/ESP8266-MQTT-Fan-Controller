// SPDX-License-Identifier: GPL-3.0-or-later
//
// Home Assistant knows a unit by the end of its MAC, so giving it a name (or another one) keeps
// the same device there, with its history, and only moves the topics.
#include "ha_discovery.h"

namespace ha {

static void entity(Print &o, const Info &i, bool &first, const char *key, const char *platform, const char *name) {
  if (!first) o.print(',');
  first = false;
  o.printf_P(PSTR("\"%s\":{\"platform\":\"%s\",\"unique_id\":\"farmfan_%s_%s\",\"name\":"), key, platform, i.mac, key);
  if (name) o.printf_P(PSTR("\"%s\""), name);
  else o.print(F("null"));
}
static void topic(Print &o, const Info &i, const char *what, const char *sub) {
  o.printf_P(PSTR(",\"%s\":\"%s/%s\""), what, i.base, sub);
}
static void number(Print &o, const Info &i, bool &first, const char *key, const char *name, int lo, int hi, const char *step, const char *unit,
                   const char *cmd = "cmd2", bool config = false) {
  char sub[32];
  entity(o, i, first, key, "number", name);
  snprintf(sub, sizeof sub, "%s/%s", cmd, key);  topic(o, i, "command_topic", sub);
  if (!strcmp(cmd, "config")) {
    topic(o, i, "state_topic", "state/config");
    o.printf_P(PSTR(",\"value_template\":\"{{ value_json.%s }}\""), key);
  } else { snprintf(sub, sizeof sub, "state/%s", key); topic(o, i, "state_topic", sub); }
  o.printf_P(PSTR(",\"min\":%d,\"max\":%d,\"step\":%s,\"mode\":\"box\",\"retain\":true"), lo, hi, step);
  if (unit[0]) o.printf_P(PSTR(",\"unit_of_measurement\":\"%s\""), unit);
  if (config) o.print(F(",\"entity_category\":\"config\""));
  o.print('}');
}

static void pin(Print &o, const Info &i, bool &first, const char *key, const char *name, bool gpio) {
  char sub[24];
  entity(o, i, first, key, "select", name);
  snprintf(sub, sizeof sub, "config/%s", key); topic(o, i, "command_topic", sub);
  topic(o, i, "state_topic", "state/config");
  if (gpio) o.printf_P(PSTR(",\"options\":[\"4\",\"5\",\"12\",\"13\",\"14\",\"15\"],\"value_template\":\"{{ value_json.%s }}\""), key);
  else o.printf_P(PSTR(",\"options\":[\"Low\",\"High\"],\"command_template\":\"{{ ['Low','High'].index(value) }}\","
                       "\"value_template\":\"{{ ['Low','High'][value_json.%s] }}\""), key);
  o.print(F(",\"entity_category\":\"config\",\"enabled_by_default\":false,\"retain\":true}"));
}

void write(Print &o, const Info &i) {
  o.printf_P(PSTR("{\"device\":{\"identifiers\":[\"farmfan_%s\"],\"name\":\"%s\",\"manufacturer\":\"m-elias\","
                  "\"model\":\"MQTT Fan Controller\",\"hw_version\":\"%s\",\"sw_version\":\"%s\",\"serial_number\":\"%s\",\"configuration_url\":\"http://%s/\"}"),
             i.mac, i.name, i.board, i.version, i.deviceId, i.ip);
  o.print(F(",\"origin\":{\"name\":\"MQTT Fan Controller\",\"support_url\":\"https://github.com/m-elias/ESP8266-MQTT-Fan-Controller\"}"));
  topic(o, i, "availability_topic", "msg/msg");
  o.print(F(",\"availability_template\":\"{{ 'offline' if value == 'Not connected!' else 'online' }}\",\"components\":{"));
  bool first = true;

  entity(o, i, first, "fan", "fan", nullptr);
  topic(o, i, "command_topic", "cmd/run");
  topic(o, i, "state_topic", "state/run");
  // state/run 2 = told to run, waiting for the start delay
  o.print(F(",\"payload_on\":\"1\",\"payload_off\":\"0\",\"state_value_template\":\"{{ '0' if value == '0' else '1' }}\",\"retain\":true"));
  if (i.hasSpeed) {
    topic(o, i, "percentage_command_topic", "cmd/speed");
    topic(o, i, "percentage_state_topic", "state/speed");
  }
  o.print('}');

  entity(o, i, first, "status", "sensor", "Status");
  topic(o, i, "state_topic", "state/run");
  o.print(F(",\"value_template\":\"{{ {'0':'Stopped','1':'Running','2':'Starting'}.get(value, value) }}\",\"icon\":\"mdi:fan-clock\"}"));

  const __FlashStringHelper *modes = i.hasSpeed ? F("'Manual','Warming','Cooling','Drying'") : F("'Manual','Warming','Cooling'");
  entity(o, i, first, "mode", "select", "Mode");
  topic(o, i, "command_topic", "cmd2/mode");
  topic(o, i, "state_topic", "state/mode");
  o.print(i.hasSpeed ? F(",\"options\":[\"Manual\",\"Warming\",\"Cooling\",\"Drying\"]") : F(",\"options\":[\"Manual\",\"Warming\",\"Cooling\"]"));
  o.print(F(",\"command_template\":\"{{ [")); o.print(modes);
  o.print(F("].index(value) }}\",\"value_template\":\"{{ [")); o.print(modes);
  o.print(F("][value | int(0)] }}\",\"icon\":\"mdi:thermostat-auto\",\"retain\":true}"));

  number(o, i, first, "triggertemp", "Trigger temperature", -40, 50, "0.5", "\u00b0C");
  if (i.hasSpeed) {
    number(o, i, first, "dryingspdfactor", "Drying speed factor", 0, 100, "1", "");
    number(o, i, first, "minspddrying", "Drying minimum speed", 0, 100, "1", "%");
    number(o, i, first, "maxspddrying", "Drying maximum speed", 0, 100, "1", "%");
  }

  // set-up, on the device's page only
  number(o, i, first, "ondelay", "Start delay", 5, 120, "1", "s", "cmd", true);
  if (i.hasSpeed) {
    entity(o, i, first, "pwmtype", "select", "Speed output");
    topic(o, i, "command_topic", "cmd/pwmtype");
    topic(o, i, "state_topic", "state/pwmtype");
    o.print(F(",\"options\":[\"Frequency\",\"Analog\"],\"command_template\":\"{{ ['Frequency','Analog'].index(value) }}\","
              "\"value_template\":\"{{ ['Frequency','Analog'][value | int(0)] }}\",\"entity_category\":\"config\",\"retain\":true}"));
    number(o, i, first, "pwmmax", "Output at 100 % speed", 0, 1023, "1", "", "cmd", true);
  }
  number(o, i, first, "kwzero", "Power reading with fan off", 0, 1023, "1", "", "config", true);
  number(o, i, first, "kwdiv", "Power reading per kW", 0, 10000, "0.01", "", "config", true);

  entity(o, i, first, "name", "text", "Name in topics");
  o.printf_P(PSTR(",\"command_topic\":\"%s/name\",\"state_topic\":\"%s/info\",\"value_template\":\"{{ value_json.name }}\","
                  "\"min\":0,\"max\":23,\"pattern\":\"[A-Za-z0-9_-]*\",\"entity_category\":\"config\",\"retain\":true}"), i.dev, i.dev);

  entity(o, i, first, "webui", "switch", "Web page");
  topic(o, i, "command_topic", "cmd/webui");
  topic(o, i, "state_topic", "state/webui");
  o.print(F(",\"payload_on\":\"1\",\"payload_off\":\"0\",\"icon\":\"mdi:web\",\"entity_category\":\"config\",\"retain\":false}"));

  // Off: after a power failure the fan stays off until the broker's command arrives
  entity(o, i, first, "resume", "switch", "Resume after power failure");
  topic(o, i, "command_topic", "config/resume");
  topic(o, i, "state_topic", "state/config");
  o.print(F(",\"value_template\":\"{{ value_json.resume }}\",\"payload_on\":\"1\",\"payload_off\":\"0\",\"entity_category\":\"config\",\"retain\":true}"));

  // Wiring: hidden until switched on in Home Assistant, as a change restarts the controller
  pin(o, i, first, "rpin", "Relay pin", true);
  pin(o, i, first, "rhigh", "Relay on when", false);
  if (i.hasSpeed) {
    pin(o, i, first, "ppin", "Speed pin", true);
    pin(o, i, first, "phigh", "Analog output on when", false);
  }

  entity(o, i, first, "reboot", "button", "Restart controller");
  topic(o, i, "command_topic", "cmd/reboot");
  o.print(F(",\"payload_press\":\"1\",\"device_class\":\"restart\",\"entity_category\":\"config\"}"));

  if (i.hasKw) {
    entity(o, i, first, "kw", "sensor", "Power");
    topic(o, i, "state_topic", "state/kw");
    o.print(F(",\"device_class\":\"power\",\"state_class\":\"measurement\",\"unit_of_measurement\":\"kW\"}"));
  }

  entity(o, i, first, "rssi", "sensor", "Wi-Fi signal");
  topic(o, i, "state_topic", "state/rssi");
  o.print(F(",\"device_class\":\"signal_strength\",\"unit_of_measurement\":\"dBm\",\"entity_category\":\"diagnostic\"}"));
  o.print(F("}}"));
}

// Commands only: every fan copies what arrives on <prefix>/allfans/... to its own topics.
static void all(Print &o, const char *prefix, bool &first, const char *key, const char *platform, const char *name, const char *sub) {
  if (!first) o.print(',');
  first = false;
  o.printf_P(PSTR("\"%s\":{\"platform\":\"%s\",\"unique_id\":\"farmfan_allfans_%s\",\"name\":\"%s\",\"command_topic\":\"%s/allfans/%s\",\"retain\":false"),
             key, platform, key, name, prefix, sub);
}
void writeAll(Print &o, const char *prefix) {
  o.print(F("{\"device\":{\"identifiers\":[\"farmfan_allfans\"],\"name\":\"All fans\",\"manufacturer\":\"m-elias\",\"model\":\"MQTT Fan Controller\"},"
            "\"origin\":{\"name\":\"MQTT Fan Controller\"},\"components\":{"));
  bool first = true;
  all(o, prefix, first, "start", "button", "Start all", "cmd/run");
  o.print(F(",\"payload_press\":\"1\",\"icon\":\"mdi:fan\"}"));
  all(o, prefix, first, "stop", "button", "Stop all", "cmd/run");
  o.print(F(",\"payload_press\":\"0\",\"icon\":\"mdi:fan-off\"}"));
  all(o, prefix, first, "speed", "number", "Speed for all", "cmd/speed");
  o.print(F(",\"min\":0,\"max\":100,\"step\":1,\"mode\":\"box\",\"unit_of_measurement\":\"%\"}"));
  all(o, prefix, first, "mode", "select", "Mode for all", "cmd2/mode");
  o.print(F(",\"options\":[\"Manual\",\"Warming\",\"Cooling\",\"Drying\"],"
            "\"command_template\":\"{{ ['Manual','Warming','Cooling','Drying'].index(value) }}\"}"));
  all(o, prefix, first, "triggertemp", "number", "Trigger temperature for all", "cmd2/triggertemp");
  o.print(F(",\"min\":-40,\"max\":50,\"step\":0.5,\"mode\":\"box\",\"unit_of_measurement\":\"\u00b0C\"}"));
  o.print(F("}}"));
}

}  // namespace ha
