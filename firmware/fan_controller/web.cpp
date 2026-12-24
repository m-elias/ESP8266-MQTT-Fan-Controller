// MQTT fan controller: its own web pages and APIs. The shared parts (network, sign-in, firmware
// updates, Network and Update pages, styles) come from esp-webui-core (src/webui).
// SPDX-License-Identifier: GPL-3.0-or-later
#include "web.h"
#include "web_pages.h"
#include "board.h"
#include "settings.h"
#include "fan.h"
#include "automode.h"
#include "mqtt.h"
#include "src/webui/webui.h"
#if WEBUI_PAGES_GZ
#include "pages_gz.h"
#endif
#include "src/webui/net.h"
#include "src/webui/ota.h"
#include "src/webui/restarts.h"

namespace web {

using settings::S;

// the automatic modes, Home Assistant and power settings: for the pages and the backup
static String autoJson() {
  String j = ",\"ha\":" + String(S.ha ? "true" : "false") + ",\"mode\":" + String(S.mode) + ",\"trigger\":" + String(S.trigger, 1);
  j += ",\"dfac\":" + String(S.dryFactor) + ",\"dmin\":" + String(S.dryMin) + ",\"dmax\":" + String(S.dryMax);
  j += ",\"ttop\":\"" + net::jsonEscape(S.tempTopic) + "\",\"htop\":\"" + net::jsonEscape(S.humTopic) + "\"";
  j += ",\"kwz\":" + String(S.kwZero) + ",\"kwd\":" + String(S.kwDiv, 2);
  return j;
}

static String fanJson() {
  const fan::State st = fan::state();
  String j = "{\"id\":\"" + net::jsonEscape(S.id) + "\",\"mqtt\":" + String(mqtt::connected() ? "true" : "false");
  j += ",\"mqttText\":\"" + String(mqtt::stateText()) + "\",\"host\":\"" + net::jsonEscape(S.host) + "\",\"port\":" + String(S.port);
  j += ",\"user\":\"" + net::jsonEscape(S.user) + "\",\"pwSet\":" + String(S.pw.length() ? "true" : "false");
  j += ",\"prefix\":\"" + net::jsonEscape(S.prefix) + "\"";
  j += ",\"run\":" + String(st.run) + ",\"speed\":" + String(st.speed) + ",\"pwm\":" + String(st.pwm) + ",\"wait\":" + String(st.waitS);
  j += ",\"power\":" + String(mqtt::powerReading());
  static const uint8_t pins[] = FAN_PINS;
  j += FAN_HAS_SPEED ? ",\"hasSpeed\":true,\"pins\":[" : ",\"hasSpeed\":false,\"pins\":[";
  for (size_t i = 0; i < sizeof pins; i++) { if (i) j += ','; j += String(pins[i]); }
  j += "]";
  j += ",\"kw\":" + (S.kwDiv > 0 ? String(mqtt::kw(), 1) : String("null"));
  j += ",\"note\":\"" + String(automode::note()) + "\",\"outT\":" + (automode::haveTemp() ? String(automode::temp(), 1) : String("null"));
  j += ",\"outH\":" + (automode::haveHum() ? String(automode::hum(), 0) : String("null"));
  j += autoJson();
  j += ",\"pwmtype\":" + String(S.pwmType) + ",\"pwmmax\":" + String(S.pwmMax) + ",\"ondelay\":" + String(S.onDelay);
  j += ",\"resume\":" + String(S.resume ? "true" : "false") + ",\"after\":" + String(S.resumeAfter);
  j += ",\"rpin\":" + String(S.relayPin) + ",\"rhigh\":" + String(S.relayHigh ? "true" : "false");
  j += ",\"ppin\":" + String(S.pwmPin) + ",\"phigh\":" + String(S.pwmHigh ? "true" : "false") + "}";
  return j;
}

static bool validPrefix(const String &p) {
  if (p.length() < 1 || p.length() > 40 || p[0] == '/' || p[p.length() - 1] == '/') return false;
  for (size_t i = 0; i < p.length(); i++) {
    const char c = p[i];
    if (!isalnum((unsigned char)c) && c != '-' && c != '_' && c != '/') return false;
  }
  return p.indexOf("//") < 0;
}

static void addRoutes() {
  webui::server().on("/", HTTP_GET, [](AsyncWebServerRequest *r) { WEBUI_SEND_PAGE(r, STATUS_PAGE); });
  webui::server().on("/settings", HTTP_GET, [](AsyncWebServerRequest *r) { WEBUI_SEND_PAGE(r, SETTINGS_PAGE); });

  // Start / stop / speed, as an MQTT command would. Also sent to the broker (retained) so what it
  // holds is what the fan is doing.
  webui::server().on("/api/fan/cmd", HTTP_POST, [](AsyncWebServerRequest *r) {
    if (r->hasParam("speed", true)) {
      const int sp = webui::formArg(r, "speed").toInt();
      if (sp < 0 || sp > 100) { r->send(400, "text/plain", "Speed: 0 to 100 %."); return; }
      automode::speedByHand(sp);
      fan::cmdSpeed(sp);
      char b[8]; itoa(sp, b, 10);
      mqtt::pub("cmd/speed", b);
    }
    if (r->hasParam("run", true)) {
      const int run = webui::formArg(r, "run").toInt() ? 1 : 0;
      automode::runByHand(run);
      fan::cmdRun(run);
      mqtt::pub("cmd/run", run ? "1" : "0");
    }
    webui::sendJson(r, fanJson());
  });

  webui::server().on("/api/fan/config", HTTP_POST, [](AsyncWebServerRequest *r) {
    bool restart = false, reconnect = false, fanChanged = false;
    settings::Settings n = S;   // changes are checked together, then kept

    if (r->hasParam("host", true)) {
      n.id = webui::formArg(r, "id"); n.id.trim();
      n.host = webui::formArg(r, "host"); n.host.trim();
      n.user = webui::formArg(r, "user"); n.user.trim();
      n.prefix = webui::formArg(r, "prefix"); n.prefix.trim();
      const int port = webui::formArg(r, "port").toInt();
      const String pw = webui::formArg(r, "pw");
      if (!settings::validId(n.id)) { r->send(400, "text/plain", "Client ID: 1 to 23 letters, numbers, - or _."); return; }
      if (n.host.length() < 1 || n.host.length() > 64 || n.host.indexOf(' ') >= 0) { r->send(400, "text/plain", "Enter the broker's address."); return; }
      if (port < 1 || port > 65535) { r->send(400, "text/plain", "Port: 1 to 65535."); return; }
      if (n.user.length() > 32 || pw.length() > 48) { r->send(400, "text/plain", "User up to 32 and password up to 48 characters."); return; }
      if (!validPrefix(n.prefix)) { r->send(400, "text/plain", "Topic prefix: letters, numbers, - _ and /, like farm/fans."); return; }
      n.port = port;
      if (pw.length()) n.pw = pw;
      if (!n.user.length()) n.pw = "";
      reconnect = true;
    }
    if (r->hasParam("pwmmax", true)) {
      const int type = webui::formArg(r, "pwmtype").toInt();
      const int pmax = webui::formArg(r, "pwmmax").toInt();
      const int dly = webui::formArg(r, "ondelay").toInt();
      const int after = webui::formArg(r, "after").toInt();
      if (type < 0 || type > 1) { r->send(400, "text/plain", "Pick the speed output."); return; }
      if (pmax < 0 || pmax > 1023) { r->send(400, "text/plain", "Output at 100 %: 0 to 1023."); return; }
      if (dly < 5 || dly > 120) { r->send(400, "text/plain", "Start delay: 5 to 120 seconds."); return; }
      if (after < 10 || after > 3600) { r->send(400, "text/plain", "Wait: 10 to 3600 seconds."); return; }
      n.pwmType = type; n.pwmMax = pmax; n.onDelay = dly; n.resumeAfter = after;
      n.resume = webui::formArg(r, "resume") == "1";
      fanChanged = true;
    }
    bool autoChanged = false;
    if (r->hasParam("mode", true)) {
      const int mode = webui::formArg(r, "mode").toInt(), fac = webui::formArg(r, "dfac").toInt();
      const int lo = webui::formArg(r, "dmin").toInt(), hi = webui::formArg(r, "dmax").toInt();
      const float trig = webui::formArg(r, "trigger").toFloat();
      n.tempTopic = webui::formArg(r, "ttop"); n.tempTopic.trim();
      n.humTopic = webui::formArg(r, "htop"); n.humTopic.trim();
      if (mode < 0 || mode > (FAN_HAS_SPEED ? 3 : 2)) { r->send(400, "text/plain", "Pick a mode."); return; }
      if (trig < -40 || trig > 50) { r->send(400, "text/plain", "Trigger temperature: -40 to 50 \u00b0C."); return; }
      if (fac < 0 || fac > 100) { r->send(400, "text/plain", "Drying speed factor: 0 to 100."); return; }
      if (lo < 0 || hi > 100 || lo > hi) { r->send(400, "text/plain", "Drying speeds: 0 to 100 %, the lowest first."); return; }
      if (n.tempTopic.length() > 80 || n.humTopic.length() > 80) { r->send(400, "text/plain", "Topics: up to 80 characters."); return; }
      reconnect = reconnect || n.tempTopic != S.tempTopic || n.humTopic != S.humTopic;
      n.mode = mode; n.trigger = trig; n.dryFactor = fac; n.dryMin = lo; n.dryMax = hi;
      autoChanged = true;
    }
    if (r->hasParam("kwd", true)) {
      const int z = webui::formArg(r, "kwz").toInt();
      const float d = webui::formArg(r, "kwd").toFloat();
      if (z < 0 || z > 1023) { r->send(400, "text/plain", "Reading with the fan off: 0 to 1023."); return; }
      if (d < 0 || d > 10000) { r->send(400, "text/plain", "Reading per kW: 0 to 10000."); return; }
      n.kwZero = z; n.kwDiv = d;
      n.ha = webui::formArg(r, "ha") == "1";
      mqtt::announce();
    }
    if (r->hasParam("rpin", true)) {
      const int rp = webui::formArg(r, "rpin").toInt(), pp = webui::formArg(r, "ppin").toInt();
      if (!settings::validPin(rp) || (FAN_HAS_SPEED && !settings::validPin(pp))) { r->send(400, "text/plain", "Pick pins from the lists."); return; }
      if (!settings::validPins(rp, pp)) { r->send(400, "text/plain", "The relay and the speed output need different pins."); return; }
      n.relayPin = rp; n.pwmPin = FAN_HAS_SPEED ? pp : S.pwmPin;
      n.relayHigh = webui::formArg(r, "rhigh") == "1";
      n.pwmHigh = webui::formArg(r, "phigh") == "1";
      restart = rp != S.relayPin || n.pwmPin != S.pwmPin || n.relayHigh != S.relayHigh || n.pwmHigh != S.pwmHigh;
    }
    S = n;
    settings::save();
    if (fanChanged) fan::settingsChanged();
    if (autoChanged) { automode::publishState(); automode::tellBroker(); }
    if (reconnect) mqtt::reconnect();
    webui::sendJson(r, fanJson());
    if (restart) { restarts::because("Pins changed"); ota::scheduleRestart(800); }
  });
}

void begin() { addRoutes(); }

}  // namespace web

namespace webui {

// /api/status gets the fan's part (the Status and Settings pages use it).
void appStatus(String &j) { j += ",\"fan\":" + web::fanJson(); }

// The fan's part of the backup (the broker password only with the passwords ticked).
void appBackup(String &j, bool secrets) {
  using settings::S;
  j += ",\"fan\":{\"id\":\"" + net::jsonEscape(S.id) + "\",\"host\":\"" + net::jsonEscape(S.host) + "\",\"port\":" + String(S.port);
  j += ",\"user\":\"" + net::jsonEscape(S.user) + "\",\"prefix\":\"" + net::jsonEscape(S.prefix) + "\"";
  j += ",\"pwmtype\":" + String(S.pwmType) + ",\"pwmmax\":" + String(S.pwmMax) + ",\"ondelay\":" + String(S.onDelay);
  j += ",\"resume\":" + String(S.resume ? "true" : "false") + ",\"after\":" + String(S.resumeAfter);
  j += ",\"rpin\":" + String(S.relayPin) + ",\"rhigh\":" + String(S.relayHigh ? "true" : "false");
  j += ",\"ppin\":" + String(S.pwmPin) + ",\"phigh\":" + String(S.pwmHigh ? "true" : "false");
  j += web::autoJson();
  if (secrets) j += ",\"pw\":\"" + net::jsonEscape(S.pw) + "\"";
  j += "}";
}

}  // namespace webui
