// MQTT fan controller: the names that make this firmware "this project" (used by src/webui too).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#define APP_NAME            "Fan Controller"
#define APP_BANNER          "MQTT Fan Controller"
#define APP_HOSTNAME        "fan-controller"       // default <name>.local
#define APP_HOTSPOT_PREFIX  "FanCtl-"              // + last 4 hex digits of the MAC
#define APP_FW_MARKER       "MQTTFANCTL-FW"        // must be in every firmware image
#define APP_COOKIE          "fanctl"               // sign-in cookie name

// ---- the shared web UI (src/webui, esp-webui-core): see its webui_config.h ----
#define WEBUI_TABS "[['/','Status','Status'],['/settings','Settings','Settings'],['/network','Network','Net'],['/update','Update','Update']]"
#define WEBUI_APP_NAMESPACES "fan", "fanst"
#define WEBUI_HOSTNAME_MAC 1         // many of these on one network: fan-controller-3b02.local (until the client ID names it)
#define WEBUI_HOMESCREEN 0           // only the admin opens these pages: no home-screen icon
#define WEBUI_BACKUP_WHAT "One file with the MQTT connection, the fan settings and the pins."

// Restore: the fan's part of a backup file (web.cpp appBackup writes it).
// (Plain string pieces, not a multi-line raw string: the ESP8266 build's include scan can't read those.)
#define WEBUI_RESTORE_APP_JS \
  "const f=b.fan;" \
  "if(!f) throw 'That file isn\\'t a backup from this kind of device.';" \
  "let r=await post('/api/fan/config',Object.assign({id:f.id,host:f.host,port:f.port,user:f.user,prefix:f.prefix},f.pw!==undefined?{pw:f.pw}:{},f.hostid!==undefined?{hostid:f.hostid?'1':'0'}:{}));" \
  "if(!r.ok) throw r.text;" \
  "r=await post('/api/fan/config',{pwmtype:f.pwmtype,pwmmax:f.pwmmax,ondelay:f.ondelay,resume:f.resume?'1':'0',after:f.after});" \
  "if(!r.ok) throw r.text;" \
  "r=await post('/api/fan/config',{rpin:f.rpin,rhigh:f.rhigh?'1':'0',ppin:f.ppin,phigh:f.phigh?'1':'0'});" \
  "if(!r.ok) throw r.text;"
