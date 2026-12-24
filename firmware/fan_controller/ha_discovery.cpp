// SPDX-License-Identifier: GPL-3.0-or-later
//
// Entity IDs in Home Assistant hang on the fan's MQTT client ID, not on the board, so a
// replacement board with the same ID takes the old one's place.
#include "ha_discovery.h"

namespace ha {

static void entity(Print &o, const Info &i, bool &first, const char *key, const char *platform, const char *name) {
  if (!first) o.print(',');
  first = false;
  o.printf_P(PSTR("\"%s\":{\"platform\":\"%s\",\"unique_id\":\"farmfan_%s_%s\",\"name\":"), key, platform, i.id, key);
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
  snprintf(sub, sizeof sub, "state/%s", key); topic(o, i, "state_topic", sub);
  o.printf_P(PSTR(",\"min\":%d,\"max\":%d,\"step\":%s,\"mode\":\"box\",\"retain\":true"), lo, hi, step);
  if (unit[0]) o.printf_P(PSTR(",\"unit_of_measurement\":\"%s\""), unit);
  if (config) o.print(F(",\"entity_category\":\"config\""));
  o.print('}');
}

void write(Print &o, const Info &i) {
  o.printf_P(PSTR("{\"device\":{\"identifiers\":[\"farmfan_%s\"],\"name\":\"%s\",\"manufacturer\":\"m-elias\","
                  "\"model\":\"MQTT Fan Controller\",\"hw_version\":\"%s\",\"sw_version\":\"%s\",\"configuration_url\":\"http://%s/\"}"),
             i.id, i.id, i.board, i.version, i.ip);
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
