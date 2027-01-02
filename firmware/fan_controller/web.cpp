// MQTT fan controller: its one plain web page (the rules: "The plain page" in src/webui/DESIGN.md).
// Inline style, nothing that refreshes by itself: one request per page load, which is what keeps
// the ESP8266's memory free.
// The network, sign-in, firmware updates and log come from the shared core (src/webui); its own
// pages and routes aren't used.
//
// The server runs only while it may be needed, and is removed (with its routes) otherwise:
//  - until set-up is done (admin password set and the broker reached once),
//  - for the first 10 minutes after start-up,
//  - while the setup hotspot is open,
//  - while Wi-Fi works but the broker has been gone for 2 minutes,
//  - after <prefix>/<name>/cmd/webui gets "1" ("0" turns it off),
//  - and for 30 minutes after each visit.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "web.h"
#include "app_config.h"
#include "settings.h"
#include "fan.h"
#include "automode.h"
#include "mqtt.h"
#include "board.h"
#include "wiring.h"
#include "inverter.h"
#include "src/webui/webui.h"
#include "src/webui/net.h"
#include "src/webui/ota.h"
#include "src/webui/auth.h"
#include "src/webui/devlog.h"
#include "src/webui/restarts.h"
#include <ESP8266WiFi.h>
#include <ESPAsyncWebServer.h>

#ifndef FW_VERSION
#define FW_VERSION "dev"
#endif

namespace web {

using settings::S;

static const uint32_t START_MS     = 10UL * 60 * 1000;   // on after start-up
static const uint32_t IDLE_OFF_MS  = 30UL * 60 * 1000;   // off after this long with no visit
static const uint32_t MQTT_LOST_MS = 2UL * 60 * 1000;    // on when the broker has been gone this long

static AsyncWebServer *s_srv = nullptr;
static AsyncHeaderFreeMiddleware s_headers;
static uint32_t s_lastVisit = 0, s_remoteUntil = 0;
static bool s_startOver = false;        // the start-up window has passed, or "0" came over MQTT
static String s_note;                   // one message for the next page load
static bool s_noteBad = false;
static String s_upErr;
static bool s_upDone = false;

bool on() { return s_srv != nullptr; }

static void note(const String &t, bool bad = false) { s_note = t; s_noteBad = bad; }

static String esc(const String &s) {
  String o; o.reserve(s.length() + 8);
  for (char c : s) {
    switch (c) {
      case '&': o += "&amp;"; break;
      case '<': o += "&lt;"; break;
      case '>': o += "&gt;"; break;
      case '"': o += "&quot;"; break;
      default: o += c;
    }
  }
  return o;
}

static bool admin(AsyncWebServerRequest *r) { return auth::adminSet() && auth::roleOf(r) == auth::Role::Admin; }

static String kb(uint32_t b) { return String((b + 512) / 1024) + " KB"; }

static String upText(uint32_t s) {
  char b[24];
  if (s >= 86400) snprintf(b, sizeof b, "%lu d %lu h", (unsigned long)(s / 86400), (unsigned long)(s / 3600 % 24));
  else if (s >= 3600) snprintf(b, sizeof b, "%lu h %lu min", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60));
  else snprintf(b, sizeof b, "%lu min", (unsigned long)(s / 60));
  return b;
}

static String row(const char *k, const String &v) { return "<tr><th>" + String(k) + "</th><td>" + v + "</td></tr>"; }

static const char STYLE[] PROGMEM =
  "body{font:16px/1.4 system-ui,sans-serif;margin:0 auto;max-width:640px;padding:12px;background:#f4f5f7;color:#1f2933}"
  "h1{font-size:22px;margin:4px 0 12px}h1 small{color:#6b7280;font-size:15px;font-weight:normal}"
  "h2{font-size:17px;margin:20px 0 8px}section{background:#fff;border-radius:8px;padding:10px 14px;margin:10px 0}"
  "table{border-collapse:collapse;width:100%}th,td{text-align:left;padding:4px 6px;border-bottom:1px solid #eef0f3;vertical-align:top}"
  "th{color:#6b7280;font-weight:normal;width:38%}input,select{font:inherit;padding:7px;width:100%;box-sizing:border-box;margin:3px 0 8px;"
  "border:1px solid #cfd4da;border-radius:6px}button{font:inherit;padding:8px 14px;border:0;border-radius:6px;background:#2f6fb2;"
  "color:#fff;margin:2px 4px 2px 0}button.alt{background:#6b7280}button.bad{background:#b83b3b}"
  "pre{white-space:pre-wrap;font-size:12px;margin:0}.note{padding:8px 12px;border-radius:6px;background:#dff3e4}"
  ".show{display:block;margin:-4px 0 8px;color:#6b7280;font-size:14px}.show input{width:auto;margin:0}"
  ".note.bad{background:#fbe0e0}.hint{color:#6b7280;font-size:13px;margin:0 0 6px}form{margin:0}";

// Ends every page: a "Show password" tick under each password field (what is typed; a saved
// password is never sent to the page).
static const char PAGE_END[] PROGMEM =
  "<script>document.querySelectorAll('input[type=password]').forEach(function(i){var l=document.createElement('label'),"
  "c=document.createElement('input');c.type='checkbox';l.className='show';c.onchange=function(){i.type=c.checked?'text':'password'};"
  "l.appendChild(c);l.appendChild(document.createTextNode(' Show password'));i.parentNode.insertBefore(l,i.nextSibling)})</script></body></html>";

// The page, sent in pieces as the connection takes them (no big String held).
static bool piece(int i, String &o, bool setup, bool signedIn) {
  switch (i) {
    case 0: {
      o = F("<!DOCTYPE html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
            "<link rel=icon href='data:,'><title>");
      o += esc(settings::topicName()); o += F(" - " APP_NAME "</title><style>");
      o += FPSTR(STYLE);
      o += F("</style></head><body><h1>");
      o += esc(settings::topicName());
      if (S.name.length()) { o += F(" <small>"); o += settings::deviceId(); o += F("</small>"); }
      o += F("</h1>");
      if (s_note.length()) { o += String("<p class='note") + (s_noteBad ? " bad" : "") + "'>" + esc(s_note) + "</p>"; s_note = ""; }
      return true;
    }
    case 1:
      if (setup) {
        o = F("<section><h2>Set the admin password</h2><form method=post action=/setup>"
              "<input type=password name=pw minlength=8 required autocomplete=new-password placeholder='8 characters or more'>"
              "<input type=password name=pw2 required autocomplete=new-password placeholder='The same again'>"
              "<button>Save</button></form></section>");
        o += FPSTR(PAGE_END);
        return true;
      }
      if (!signedIn) {
        o = F("<section><h2>Sign in</h2><form method=post action=/login>"
              "<input type=password name=pw required autocomplete=current-password placeholder='Admin password'>"
              "<button>Sign in</button></form><p class=hint>Forgot it? Hold the board's FLASH button for 10 seconds.</p>"
              "</section>");
        o += FPSTR(PAGE_END);
        return true;
      }
      {
        const bool linked = WiFi.status() == WL_CONNECTED;
        o = F("<section><h2>Status</h2><table>");
        o += row("Firmware", FW_VERSION);
        o += row("Running for", upText(millis() / 1000));
        o += row("Memory", "free " + kb(webui::memFree()) + ", lowest " + kb(webui::memLowest()) + ", biggest block " + kb(webui::memBlock()));
        String w = String(net::modeName());
        if (linked) w = "\"" + esc(net::activeSsid()) + "\", " + String(WiFi.RSSI()) + " dBm, " + WiFi.BSSIDstr() + " ch " + String(WiFi.channel());
        if (net::mode() == net::Mode::Hotspot) w += ", hotspot " + net::hotspotSsid() + " up";
        o += row("Wi-Fi", w);
        o += row("Address", net::ip().toString() + ", " + String(settings::deviceId()) + ".local");
      }
      return true;
    case 2: {
      if (setup || !signedIn) return false;
      const fan::State st = fan::state();
      o = row("MQTT", esc(mqtt::stateText()) + ", " + esc(S.host) + ":" + String(S.port) + (settings::brokerOverridden() ? " (set here)" : " (built in)"));
      o += row("Client ID", settings::deviceId());
      o += row("Topics", esc(S.prefix) + "/" + esc(settings::topicName()) + "/...");
      o += row("Fan", String(st.run == 1 ? "running" : st.run == 2 ? "starting" : "stopped") + ", " + String(st.speed) + " %, output " + String(st.pwm));
      if (settings::modbus()) o += row("Inverter", inverter::text());
      static const char *const modes[] = {"manual", "warming", "cooling", "drying"};
      String md = modes[S.mode & 3];
      if (S.mode == 1 || S.mode == 2) md += ", trigger " + String(S.trigger, 1) + " &deg;C";
      if (S.mode) md += String("<br>") + automode::note();
      o += row("Mode", md);
      o += row("Outside", automode::haveTemp() ? String(automode::temp(), 1) + " &deg;C" + (automode::haveHum() ? ", " + String(automode::hum(), 0) + " %" : String("")) : String("no reading"));
      o += row("Power", (S.kwDiv > 0 || settings::modbus() ? String(mqtt::kw(), 1) + " kW, " : String("")) + "reading " + String(mqtt::powerReading()));
      o += F("</table></section>");
      if (!FAN_FIXED_WIRING) {
        o += F("<section><h2>Inverter connection</h2>");
        if (!S.wiring) o += F("<p class='note bad'>Not chosen yet: the fan can't run.</p>");
        if (fan::commandedOn()) o += String("<p>") + wiring::LIST[S.wiring].name + F("</p><p class=hint>Stop the fan to change it.</p>");
        else {
          o += F("<form method=post action=/wiring><select name=w>");
          for (uint8_t k = 0; k < wiring::COUNT; k++)
            o += String("<option value=") + String(k) + (k == S.wiring ? " selected>" : ">") + wiring::LIST[k].name + "</option>";
          o += F("</select><button>Save</button></form><p class=hint>A change restarts the controller with the fan stopped and the mode on manual.</p>");
        }
        o += F("</section>");
      }
      return true;
    }
    case 3: {
      o = F("<section><h2>Log</h2><pre>");
      char line[100]; uint32_t at;
      for (int k = 0; devlog::line(k, line, sizeof line, at); k++) {
        const uint32_t s = at / 1000;
        char t[16]; snprintf(t, sizeof t, s < 3600 ? "%4lus " : "%3luh%02lum ", (unsigned long)(s < 3600 ? s : s / 3600), (unsigned long)(s / 60 % 60));
        o += t; o += esc(line); o += '\n';
      }
      o += F("</pre></section>");
      return true;
    }
    case 4:
      o = F("<section><h2>Firmware update</h2><form id=fw method=post action=/update enctype=multipart/form-data>"
            "<input type=file name=fw accept=.bin required><button>Install</button></form>"
            "<p id=fwm class=note hidden></p>"
            "<p class=hint>The -ota.bin file. The controller restarts with it; the fan carries on.</p></section>"
            // Progress while the file uploads (it's written to flash as it comes), then a wait for the
            // restart; without scripts the form still posts as before.
            "<script>(function(){var f=document.getElementById('fw'),m=document.getElementById('fwm'),"
            "d=sessionStorage.getItem('fwdone');function s(t,bad){m.hidden=false;m.className=bad?'note bad':'note';m.textContent=t}"
            "if(d){sessionStorage.removeItem('fwdone');s('Update done: now running '+d+'.')}"
            "f.onsubmit=function(e){e.preventDefault();var b=f.querySelector('button'),x=new XMLHttpRequest();b.disabled=true;"
            "s('Uploading: 0 %');x.upload.onprogress=function(e){if(e.lengthComputable)s('Uploading and writing: '+Math.floor(e.loaded*100/e.total)+' %')};"
            "x.onload=function(){if(x.status!=200){s(x.responseText||'The update failed.',1);b.disabled=false;return}"
            "s('Installed. Restarting with it: this page reloads when the controller is back.');var t=Date.now();"
            "setTimeout(function p(){var y=new XMLHttpRequest();y.open('GET','/up?'+Date.now());y.timeout=3000;"
            "y.onload=function(){if(y.status==200){sessionStorage.setItem('fwdone',y.responseText);location.replace('/')}else setTimeout(p,2000)};"
            "y.onerror=y.ontimeout=function(){if(Date.now()-t>120000)s('No answer after 2 minutes: open this page again in a moment.',1);else setTimeout(p,2000)};"
            "y.send()},5000)};x.onerror=function(){s('The upload stopped. Check the connection and try again.',1);b.disabled=false};"
            "x.open('POST','/update?js=1');x.send(new FormData(f))}})()</script>"
            "<section><h2>Name</h2><form method=post action=/name>"
            "<input name=name maxlength=23 pattern='[A-Za-z0-9_\\-]*' value='");
      o += esc(S.name);
      o += F("' placeholder='");
      o += settings::deviceId();
      o += F("'><button>Save</button></form><p class=hint>The topics' name: ");
      o += esc(S.prefix);
      o += F("/<i>name</i>/... Letters, numbers, - and _; empty uses the device ID. Also set by a retained message on ");
      o += esc(S.prefix) + "/dev/" + settings::mac4() + "/name.</p></section>";
      return true;
    case 5:
      o = F("<section><h2>Wi-Fi</h2><form method=post action=/wifi><input id=ssid name=ssid maxlength=32 required placeholder='Network name' value='");
      o += esc(net::savedSsid());
      o += F("'><input type=password name=pass maxlength=64 placeholder='Password (blank keeps the saved one, same network only)'>"
             "<button>Save and join</button><button type=button class=alt id=scan>Scan</button></form><div id=nets></div>"
             // The scan runs only when asked; names are set as text, never as HTML.
             "<script>(function(){var b=document.getElementById('scan'),l=document.getElementById('nets'),n=0;"
             "function say(t){l.textContent='';var p=document.createElement('p');p.className='hint';p.textContent=t;l.appendChild(p);b.disabled=false}"
             "function ask(){var x=new XMLHttpRequest();x.open('GET','/scan?'+Date.now());x.timeout=8000;"
             "x.onload=function(){var d;try{d=JSON.parse(x.responseText)}catch(e){return say('Sign in again, then scan.')}"
             "if(d.scanning){if(++n<20)setTimeout(ask,1500);else say('No result. Try again.');return}if(d.error)return say(d.error);"
             "d.networks.sort(function(a,b){return b.rssi-a.rssi});say(d.networks.length?'Tap one to use its name. 2.4 GHz only; hidden networks are not listed.':'No networks heard.');"
             "d.networks.forEach(function(w){var k=document.createElement('button');k.type='button';k.className='alt';"
             "k.textContent=w.ssid+' ('+w.rssi+' dBm)';k.onclick=function(){document.getElementById('ssid').value=w.ssid};l.appendChild(k)})};"
             "x.onerror=x.ontimeout=function(){if(++n<20)setTimeout(ask,1500);else say('No answer. Try again.')};x.send()}"
             "b.onclick=function(){n=0;say('Scanning...');b.disabled=true;ask()}})()</script>");
      // Also when the saved network has the built-in name: its saved password can be a mistyped one.
      if (strlen(FAN_WIFI_SSID)) {
        o += F("<form method=post action=/wifi><input type=hidden name=builtin value=1><button class=alt>Use the built-in network and password (");
        o += esc(FAN_WIFI_SSID);
        o += F(")</button></form>");
      }
      o += F("<p class=hint>Joining another network ends this visit; open the page again on that network.</p></section>");
      return true;
    case 6:
      o = F("<section><h2>Broker</h2><form method=post action=/broker><input name=host maxlength=64 required placeholder='Address' value='");
      o += esc(S.host) + F("'><input name=port type=number min=1 max=65535 value='") + String(S.port);
      o += F("'><input name=user maxlength=32 placeholder='User (empty if none)' value='") + esc(S.user);
      o += F("'><input type=password name=pw maxlength=48 placeholder='Password (blank keeps the saved one)'>"
             "<input name=prefix maxlength=40 required value='") + esc(S.prefix);
      o += F("'><button>Save</button></form>");
      if (settings::brokerOverridden()) o += F("<form method=post action=/broker><input type=hidden name=builtin value=1><button class=alt>Use the built-in broker</button></form>");
      o += F("</section>");
      return true;
    case 7:
      o = F("<section><h2>This controller</h2><form method=post action=/restart style='display:inline'><button class=alt>Restart</button></form>"
            "<form method=post action=/logout style='display:inline'><button class=alt>Sign out</button></form>"
            "<p class=hint>This page turns itself off after 30 minutes without a visit. It comes back for 10 minutes after "
            "a start-up, while the hotspot is open, when the broker has been gone 2 minutes, or with \"1\" on ");
      o += esc(S.prefix) + "/" + esc(settings::topicName()) + F("/cmd/webui.</p></section>");
      o += FPSTR(PAGE_END);
      return true;
  }
  return false;
}

static void sendPage(AsyncWebServerRequest *r) {
  const bool setup = !auth::adminSet(), signedIn = admin(r);
  webui::sendPieces(r, "text/html", [setup, signedIn](int i, String &o) { return piece(i, o, setup, signedIn); });
}

static String arg(AsyncWebServerRequest *r, const char *k) { String v = webui::formArg(r, k); v.trim(); return v; }

static bool validPrefix(const String &p) {
  if (p.length() < 1 || p.length() > 40 || p[0] == '/' || p[p.length() - 1] == '/') return false;
  for (size_t i = 0; i < p.length(); i++) {
    const char c = p[i];
    if (!isalnum((unsigned char)c) && c != '-' && c != '_' && c != '/') return false;
  }
  return p.indexOf("//") < 0;
}

static void addRoutes() {
  AsyncWebServer &sv = *s_srv;
  sv.on("/", HTTP_GET, [](AsyncWebServerRequest *r) { sendPage(r); });
  // The update script asks this until the controller answers again after its restart.
  sv.on("/up", HTTP_GET, [](AsyncWebServerRequest *r) { r->send(200, "text/plain", FW_VERSION); });

  sv.on("/setup", HTTP_POST, [](AsyncWebServerRequest *r) {
    if (auth::adminSet()) { webui::redirect(r, "/"); return; }
    if (webui::formArg(r, "pw") != webui::formArg(r, "pw2")) { note("The two passwords differ.", true); webui::redirect(r, "/"); return; }
    AsyncWebServerResponse *res = r->beginResponse(302, "text/plain", "");
    res->addHeader("Location", "/");
    const String e = auth::setupAdmin(webui::formArg(r, "pw"), res);
    if (e.length()) { delete res; note(e, true); webui::redirect(r, "/"); return; }
    r->send(res);
  });
  sv.on("/login", HTTP_POST, [](AsyncWebServerRequest *r) {
    auth::Role role = auth::Role::None;
    AsyncWebServerResponse *res = r->beginResponse(302, "text/plain", "");
    res->addHeader("Location", "/");
    const String e = auth::login("", webui::formArg(r, "pw"), res, role);
    if (e.length()) { delete res; note(e, true); webui::redirect(r, "/"); return; }
    r->send(res);
  });
  sv.on("/logout", HTTP_POST, [](AsyncWebServerRequest *r) {
    AsyncWebServerResponse *res = r->beginResponse(302, "text/plain", "");
    res->addHeader("Location", "/");
    auth::logout(r, res);
    r->send(res);
  });

  // Everything below needs the admin.
  sv.on("/name", HTTP_POST, [](AsyncWebServerRequest *r) {
    if (!admin(r)) { webui::redirect(r, "/"); return; }
    String n = arg(r, "name");
    if (n == settings::deviceId()) n = "";
    if (!settings::setName(n, true)) note("Name: letters, numbers, - and _ (up to 23).", true);
    else { note(n.length() ? "Name saved: topics " + S.prefix + "/" + n + "/..." : String("Name cleared: the device ID is used.")); mqtt::nameChanged(); }
    webui::redirect(r, "/");
  });
  sv.on("/wiring", HTTP_POST, [](AsyncWebServerRequest *r) {
    if (!admin(r)) { webui::redirect(r, "/"); return; }
    const String w = arg(r, "w");
    const bool same = w.length() && w.toInt() == S.wiring;
    const char *e = w.length() ? fan::changeWiring(w.toInt()) : "Choose an inverter connection.";
    if (e) note(e, true);
    else note(same ? "That is the connection in use." : "Saved. Restarting: open this page again in a moment.");
    webui::redirect(r, "/");
  });
  sv.on("/scan", HTTP_GET, [](AsyncWebServerRequest *r) {          // {"scanning":true} until it's done
    if (!admin(r)) { r->send(403, "text/plain", "Sign in"); return; }
    r->send(200, "application/json", net::scanJson());
  });
  sv.on("/wifi", HTTP_POST, [](AsyncWebServerRequest *r) {
    if (!admin(r)) { webui::redirect(r, "/"); return; }
    if (webui::formArg(r, "builtin") == "1") { net::requestForget(); note("Back to the built-in network: joining \"" FAN_WIFI_SSID "\"."); }
    else {
      const String ssid = arg(r, "ssid"), pass = webui::formArg(r, "pass");
      if (ssid.length() < 1 || ssid.length() > 32 || pass.length() > 64) note("Network name up to 32 and password up to 64 characters.", true);
      else if (!pass.length() && ssid != net::savedSsid()) note("Not saved: \"" + ssid + "\" is another network, so it needs its own password.", true);
      else { net::requestConnect(ssid, pass); note("Saved. Joining \"" + ssid + "\"..."); }
    }
    webui::redirect(r, "/");
  });
  sv.on("/broker", HTTP_POST, [](AsyncWebServerRequest *r) {
    if (!admin(r)) { webui::redirect(r, "/"); return; }
    if (webui::formArg(r, "builtin") == "1") { settings::brokerDefaults(); mqtt::reconnect(); note("Back to the built-in broker."); webui::redirect(r, "/"); return; }
    const String host = arg(r, "host"), user = arg(r, "user"), prefix = arg(r, "prefix"), pw = webui::formArg(r, "pw");
    const int port = arg(r, "port").toInt();
    String e;
    if (host.length() < 1 || host.length() > 64 || host.indexOf(' ') >= 0) e = "Enter the broker's address.";
    else if (port < 1 || port > 65535) e = "Port: 1 to 65535.";
    else if (user.length() > 32 || pw.length() > 48) e = "User up to 32 and password up to 48 characters.";
    else if (!validPrefix(prefix)) e = "Topic prefix: letters, numbers, - _ and /, like farm/fans.";
    if (e.length()) { note(e, true); webui::redirect(r, "/"); return; }
    S.host = host; S.port = port; S.user = user; S.prefix = prefix;
    if (pw.length()) S.pw = pw;
    if (!S.user.length()) S.pw = "";
    settings::saveBroker();
    mqtt::reconnect();
    note("Broker saved: connecting.");
    webui::redirect(r, "/");
  });
  sv.on("/restart", HTTP_POST, [](AsyncWebServerRequest *r) {
    if (!admin(r)) { webui::redirect(r, "/"); return; }
    note("Restarted.");
    webui::redirect(r, "/");
    restarts::because("Restart button");
    ota::scheduleRestart(800);
  });
  // Firmware upload: the body comes in chunks via the upload callback; the request callback
  // runs once at the end with the verdict.
  sv.on("/update", HTTP_POST,
    [](AsyncWebServerRequest *r) {
      if (!s_upErr.length() && !s_upDone) s_upErr = "No firmware file received.";
      const bool js = r->hasParam("js");           // the page's script: a plain answer, no redirect
      if (s_upErr.length()) {
        if (js) r->send(400, "text/plain", s_upErr);
        else { note(s_upErr, true); webui::redirect(r, "/"); }
        return;
      }
      if (js) r->send(200, "text/plain", "ok");
      else { note("Firmware received. Restarting with it: open this page again in a moment."); webui::redirect(r, "/"); }
      restarts::because("Update");
      ota::scheduleRestart();
    },
    [](AsyncWebServerRequest *r, const String &filename, size_t index, uint8_t *data, size_t len, bool final) {
      if (index == 0) {
        s_upDone = false;
        s_upErr = admin(r) ? ota::uploadStart(filename, r->contentLength()) : String("Sign in first.");
      }
      if (s_upErr.length()) return;              // ignore the rest of a refused file
      if (len) s_upErr = ota::uploadChunk(data, len, index);
      if (s_upErr.isEmpty() && final) { s_upErr = ota::uploadFinish(); s_upDone = s_upErr.isEmpty(); }
      if (s_upErr.length()) ota::uploadAbort();
    });
  // Setup hotspot: phones' "is there internet?" checks and typed addresses go to the page.
  sv.onNotFound([](AsyncWebServerRequest *r) {
    if (net::mode() == net::Mode::Hotspot) webui::redirect(r, "http://" + net::ip().toString() + "/");
    else r->send(404, "text/plain", "Not found");
  });
}

static void start(const char *why) {
  if (s_srv) return;
  s_srv = new AsyncWebServer(80);
  s_srv->addMiddleware(&s_headers);
  s_srv->addMiddleware([](AsyncWebServerRequest *, ArMiddlewareNext next) { s_lastVisit = millis() | 1; next(); });
  addRoutes();
  s_srv->begin();
  char b[96]; snprintf(b, sizeof b, "page on (%s): http://%s.local/", why, settings::deviceId());
  devlog::add("web", b);
  mqtt::pubWebState(true);
}

static void stop(const char *why) {
  if (!s_srv) return;
  delete s_srv;                       // the routes too: their memory is back
  s_srv = nullptr;
  char b[64]; snprintf(b, sizeof b, "page off (%s)", why);
  devlog::add("web", b);
  mqtt::pubWebState(false);
}

void remote(bool want) {
  if (want) { s_remoteUntil = millis() + IDLE_OFF_MS; return; }   // loop() starts it
  s_remoteUntil = 0; s_lastVisit = 0; s_startOver = true;
}

void begin() {
  for (const char *h : { "Host", "Cookie", "Content-Type", "Content-Length" }) s_headers.keep(h);
}

void loop() {
  static uint32_t at = 0;
  const uint32_t now = millis();
  if (now - at < 500) return;
  at = now;
  if (now >= START_MS) s_startOver = true;
  const char *why = nullptr;
  if (!auth::adminSet() || !mqtt::everConnected()) why = "set-up not finished";
  else if (net::mode() == net::Mode::Hotspot) why = "setup hotspot open";
  else if (WiFi.status() == WL_CONNECTED && mqtt::downFor() >= MQTT_LOST_MS) why = "broker gone 2 min";
  else if (s_remoteUntil && (int32_t)(s_remoteUntil - now) > 0) why = "asked over MQTT";
  else if (!s_startOver) why = "start-up";
  else if (s_lastVisit && now - s_lastVisit < IDLE_OFF_MS) why = "visited";
  if (why && !s_srv) start(why);
  else if (!why && s_srv) stop(s_lastVisit ? "no visits for 30 min" : "not needed");
}

}  // namespace web

// The setup hotspot is open (the page still needs the admin password), unless secrets.h has a
// password for it.
String webui::appHotspotPassword() {
  return FAN_HOTSPOT_PASS;
}
