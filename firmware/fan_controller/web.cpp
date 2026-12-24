// MQTT fan controller: its own web pages and APIs. The shared parts (network, sign-in, firmware
// updates, Network and Update pages, styles) come from esp-webui-core (src/webui).
// SPDX-License-Identifier: GPL-3.0-or-later
#include "web.h"
#include "web_pages.h"
#include "settings.h"
#include "fan.h"
#include "mqtt.h"
#include "src/webui/webui.h"
#include "src/webui/net.h"
#include "src/webui/ota.h"
#include "src/webui/restarts.h"

namespace web {

using settings::S;

// The network name: the client ID's (when it follows it), else the one saved on the Network page.
// (A change is applied by the network code's loop, so right after a save this is already the new one.)
static String netName() {
  const String h = settings::idHostname(S.id);
  return S.hostFromId && h.length() ? h : net::hostname();
}

// The network name follows the client ID (S.hostFromId). The shared network code applies it in
// its loop, mDNS too, so no restart; before it starts, it joins with the name from the outset.
void syncHostname() {
  if (!S.hostFromId) return;
  const String h = settings::idHostname(S.id);
  if (h.length() && h != net::hostname()) net::setHostname(h);
}

static String fanJson() {
  const fan::State st = fan::state();
  String j = "{\"id\":\"" + net::jsonEscape(S.id) + "\",\"mqtt\":" + String(mqtt::connected() ? "true" : "false");
  j += ",\"mqttText\":\"" + String(mqtt::stateText()) + "\",\"host\":\"" + net::jsonEscape(S.host) + "\",\"port\":" + String(S.port);
  j += ",\"user\":\"" + net::jsonEscape(S.user) + "\",\"pwSet\":" + String(S.pw.length() ? "true" : "false");
  j += ",\"prefix\":\"" + net::jsonEscape(S.prefix) + "\"";
  j += ",\"hostid\":" + String(S.hostFromId ? "true" : "false") + ",\"netName\":\"" + net::jsonEscape(netName()) + "\"";
  j += ",\"run\":" + String(st.run) + ",\"speed\":" + String(st.speed) + ",\"pwm\":" + String(st.pwm) + ",\"wait\":" + String(st.waitS);
  j += ",\"power\":" + String(mqtt::powerReading());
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
  webui::server().on("/", HTTP_GET, [](AsyncWebServerRequest *r) { webui::sendPage(r, STATUS_PAGE); });
  webui::server().on("/settings", HTTP_GET, [](AsyncWebServerRequest *r) { webui::sendPage(r, SETTINGS_PAGE); });

  // Start / stop / speed, as an MQTT command would. Also sent to the broker (retained) so what it
  // holds is what the fan is doing.
  webui::server().on("/api/fan/cmd", HTTP_POST, [](AsyncWebServerRequest *r) {
    if (r->hasParam("speed", true)) {
      const int sp = webui::formArg(r, "speed").toInt();
      if (sp < 0 || sp > 100) { r->send(400, "text/plain", "Speed: 0 to 100 %."); return; }
      fan::cmdSpeed(sp);
      char b[8]; itoa(sp, b, 10);
      mqtt::pub("cmd/speed", b);
    }
    if (r->hasParam("run", true)) {
      const int run = webui::formArg(r, "run").toInt() ? 1 : 0;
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
      if (r->hasParam("hostid", true)) n.hostFromId = webui::formArg(r, "hostid") == "1";   // older backups don't say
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
    if (r->hasParam("rpin", true)) {
      const int rp = webui::formArg(r, "rpin").toInt(), pp = webui::formArg(r, "ppin").toInt();
      if (!settings::validPin(rp) || !settings::validPin(pp)) { r->send(400, "text/plain", "Pick pins from the lists."); return; }
      if (rp == pp) { r->send(400, "text/plain", "The relay and the speed output need different pins."); return; }
      n.relayPin = rp; n.pwmPin = pp;
      n.relayHigh = webui::formArg(r, "rhigh") == "1";
      n.pwmHigh = webui::formArg(r, "phigh") == "1";
      restart = rp != S.relayPin || pp != S.pwmPin || n.relayHigh != S.relayHigh || n.pwmHigh != S.pwmHigh;
    }
    S = n;
    settings::save();
    syncHostname();
    if (fanChanged) fan::settingsChanged();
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

// The Network page shows the name without its Save button while it follows the client ID.
String appHostnameFixed() {
  using settings::S;
  if (!S.hostFromId || !settings::idHostname(S.id).length()) return String();
  return "This name follows the MQTT client ID. To set your own, untick \"Use the client ID as the network name\" on the Settings page.";
}

// The fan's part of the backup (the broker password only with the passwords ticked).
void appBackup(String &j, bool secrets) {
  using settings::S;
  j += ",\"fan\":{\"id\":\"" + net::jsonEscape(S.id) + "\",\"host\":\"" + net::jsonEscape(S.host) + "\",\"port\":" + String(S.port);
  j += ",\"user\":\"" + net::jsonEscape(S.user) + "\",\"prefix\":\"" + net::jsonEscape(S.prefix) + "\"";
  j += ",\"hostid\":" + String(S.hostFromId ? "true" : "false");
  j += ",\"pwmtype\":" + String(S.pwmType) + ",\"pwmmax\":" + String(S.pwmMax) + ",\"ondelay\":" + String(S.onDelay);
  j += ",\"resume\":" + String(S.resume ? "true" : "false") + ",\"after\":" + String(S.resumeAfter);
  j += ",\"rpin\":" + String(S.relayPin) + ",\"rhigh\":" + String(S.relayHigh ? "true" : "false");
  j += ",\"ppin\":" + String(S.pwmPin) + ",\"phigh\":" + String(S.pwmHigh ? "true" : "false");
  if (secrets) j += ",\"pw\":\"" + net::jsonEscape(S.pw) + "\"";
  j += "}";
}

}  // namespace webui
