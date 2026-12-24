// MQTT fan controller: its own pages (Status, Settings). Sign-in, setup, Network and Update, and
// the shared Settings cards, come from esp-webui-core (src/webui).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "app_config.h"
#include "src/webui/pages.h"

#define H2 WEBUI_H2

// ---- Status: what the fan is doing, with start / stop / speed ----
static const char STATUS_PAGE[] PROGMEM = PAGE_HEAD("Status - " APP_NAME) R"rawliteral(
<body><div class="container">
  <div id="msg" class="status"></div>
  <div class="cards">
  <div class="card">
    )rawliteral" H2 R"rawliteral(Fan</h2>
    <div class="status-item"><span>State</span><span id="run">…</span></div>
    <div class="status-item"><span id="waitL">Delay</span><span id="wait">…</span></div>
    <div class="status-item"><span>Speed</span><span id="speed">…</span></div>
    <div class="status-item"><span>Output</span><span id="pwm">…</span></div>
    <div class="status-item"><span>Power reading</span><span id="power">…</span></div>
    <div class="btn-row" style="margin-top:12px">
      <button class="touch-button" onclick="send({run:1})">Start</button>
      <button class="touch-button secondary" onclick="send({run:0})">Stop</button>
    </div>
    <div class="form-group" style="margin-top:12px"><label for="sp">Speed (%)</label>
      <input type="number" id="sp" min="0" max="100" step="1" inputmode="numeric"></div>
    <button class="touch-button" onclick="send({speed:$('sp').value})">Set speed</button>
    <p class="hint">The same commands as over MQTT. While the broker is connected they are also saved there, so they are what the fan comes back to after a restart.</p>
  </div>
  <div class="card">
    )rawliteral" H2 R"rawliteral(MQTT</h2>
    <div class="status-item"><span>Connection</span><span id="conn">…</span></div>
    <div class="status-item"><span>Broker</span><span id="broker">…</span></div>
    <div class="status-item"><span>Client ID</span><span id="cid">…</span></div>
    <div class="status-item"><span>Topics</span><span id="topics">…</span></div>
    <div class="status-item"><span>Firmware</span><span id="fw">…</span></div>
    <p class="hint">Without a broker connection the fan keeps doing what it was last told; it never stops or restarts because Wi-Fi or the broker went away.</p>
  </div>
  </div>
</div>
<script>
const $=id=>document.getElementById(id);
const esc=t=>{const d=document.createElement('div');d.textContent=t;return d.innerHTML;};
async function post(url,data){const r=await fetch(url,{method:'POST',body:new URLSearchParams(data)});return {ok:r.ok,text:await r.text()};}
let editing=false;
$('sp').addEventListener('focus',()=>editing=true);
function show(f){
  $('run').innerHTML=f.run==1?'<span class="badge ok">Running</span>':f.run==2?'<span class="badge warn">Starting</span>':'<span class="badge">Stopped</span>';
  $('waitL').textContent=f.run==1?'Delay after a stop':'Waiting to start';
  $('wait').textContent=f.run==1||f.wait>0?f.wait+' s':'—';
  $('speed').textContent=f.speed+' %';$('pwm').textContent=f.pwm+(f.pwmtype==0?' (×2 Hz)':' / 1023');
  $('power').textContent=f.power;
  $('conn').innerHTML='<span class="dot '+(f.mqtt?'ok':'bad')+'"></span>'+esc(f.mqttText);
  $('broker').textContent=f.host?f.host+':'+f.port:'—';$('cid').textContent=f.id;$('topics').textContent=f.prefix+'/'+f.id+'/…';
  if(!editing)$('sp').value=f.speed;
}
async function refresh(){try{const j=await (await fetch('/api/status',{cache:'no-store'})).json();show(j.fan);$('fw').textContent=j.fw||'';}catch(e){}}
async function send(d){
  const r=await post('/api/fan/cmd',d);
  if(!r.ok){msg(r.text,false);return;}
  editing=false;show(JSON.parse(r.text));
}
wuiEvery(refresh,2000,0);   // each refresh waits for the last answer
</script></body></html>)rawliteral";

// ---- Settings ----
static const char SETTINGS_PAGE[] PROGMEM = PAGE_HEAD("Settings - " APP_NAME) R"rawliteral(
<body><div class="container">
  <div id="msg" class="status"></div>
  <div class="cards">
  <div class="card">
    )rawliteral" H2 R"rawliteral(MQTT</h2>
    <div class="form-group"><label for="id">Client ID</label>
      <input type="text" id="id" autocapitalize="none" autocorrect="off" maxlength="23">
      <p class="hint">This fan's name on MQTT, as in <b>farm/fans/<i>ID</i>/cmd/run</b>. Letters, numbers, - and _ ; capitals count.</p></div>
    <label class="row" style="justify-content:space-between;cursor:pointer;margin:10px 0">
      <span>Use the client ID as the network name (<b id="hn">…</b>.local)</span><input type="checkbox" id="hostid" style="width:28px;height:28px;flex:none"></label>
    <p class="hint">On: open this fan at its client ID, in lower case with _ as -. Off: the name set on the Network page.</p>
    <div class="form-group"><label for="host">Broker address</label>
      <input type="text" id="host" autocapitalize="none" autocorrect="off" maxlength="64" placeholder="192.168.12.253"></div>
    <div class="form-group"><label for="port">Port</label><input type="number" id="port" min="1" max="65535" inputmode="numeric"></div>
    <div class="form-group"><label for="user">User</label>
      <input type="text" id="user" autocapitalize="none" autocorrect="off" maxlength="32">
      <p class="hint">Leave empty if the broker takes anyone.</p></div>
    <div class="form-group"><label for="pw">Password</label>
      <input type="password" id="pw" maxlength="48" autocomplete="new-password">
      <p class="hint">Leave blank to keep the saved one.</p></div>
    <div class="form-group"><label for="prefix">Topic prefix</label>
      <input type="text" id="prefix" autocapitalize="none" autocorrect="off" maxlength="40"></div>
    <button class="touch-button" onclick="saveMqtt()">Save</button>
  </div>
  <div class="card">
    )rawliteral" H2 R"rawliteral(Fan</h2>
    <div class="form-group"><label for="pwmtype">Speed output</label>
      <select id="pwmtype"><option value="0">Frequency (inverter input)</option><option value="1">Analog (duty cycle)</option></select></div>
    <div class="form-group"><label for="pwmmax">Output at 100 % speed</label><input type="number" id="pwmmax" min="0" max="1023" inputmode="numeric">
      <p class="hint">0 to 1023. In frequency mode the pin runs at twice this number in Hz (300 gives 600 Hz); the inverter divides that by 20.</p></div>
    <div class="form-group"><label for="ondelay">Start delay (seconds)</label><input type="number" id="ondelay" min="5" max="120" inputmode="numeric">
      <p class="hint">How long the relay waits after a stop (at full speed; less at lower speeds, never under 5 s) and after power returns, so the inverter has stopped.</p></div>
    <label class="row" style="justify-content:space-between;cursor:pointer;margin:10px 0">
      <span>Carry on with the last state if MQTT doesn't connect</span><input type="checkbox" id="resume" style="width:28px;height:28px;flex:none"></label>
    <div class="form-group"><label for="after">Wait this long first (seconds)</label><input type="number" id="after" min="10" max="3600" inputmode="numeric">
      <p class="hint">Off by default: after a restart the fan stays off until the broker is reached and sends its saved commands. With this on, a fan that was running when it lost power starts again with its last speed after this wait, if the broker still can't be reached. Once the broker connects, its commands rule.</p></div>
    <button class="touch-button" onclick="saveFan()">Save</button>
  </div>
  <div class="card">
    )rawliteral" H2 R"rawliteral(Pins</h2>
    <div class="form-group"><label for="rpin">Relay pin (GPIO)</label><select id="rpin"></select></div>
    <div class="form-group"><label for="rhigh">Relay switches on when the pin is</label>
      <select id="rhigh"><option value="1">High</option><option value="0">Low</option></select></div>
    <div class="form-group"><label for="ppin">Speed pin (GPIO)</label><select id="ppin"></select></div>
    <div class="form-group"><label for="phigh">Analog output is on when the pin is</label>
      <select id="phigh"><option value="1">High</option><option value="0">Low</option></select></div>
    <p class="hint">NodeMCU labels: GPIO 12 = D6, 13 = D7, 14 = D5, 5 = D1, 4 = D2, 15 = D8. Saving changes here restarts the controller, which switches the fan off for a moment.</p>
    <button class="touch-button" onclick="savePins()">Save and restart</button>
  </div>
  )rawliteral" WEBUI_CARD_ACCENT WEBUI_CARD_ADMIN_PASSWORD R"rawliteral(
  )rawliteral" WEBUI_CARD_THIS_DEVICE WEBUI_CARD_SIGNED_IN R"rawliteral(
  )rawliteral" WEBUI_CARD_DEVICE(" and the fan settings") R"rawliteral(
  </div>
  )rawliteral" WEBUI_RECOVERY_INFO R"rawliteral(
</div>
<script>
const $=id=>document.getElementById(id);
async function post(url,data){const r=await fetch(url,{method:'POST',body:new URLSearchParams(data)});return {ok:r.ok,text:await r.text()};}
for(const p of [4,5,12,13,14,15])for(const s of ['rpin','ppin']){const o=document.createElement('option');o.value=p;o.textContent='GPIO '+p;$(s).appendChild(o);}
// The client ID as a network name, as the device makes it (settings::idHostname).
const idHost=id=>id.toLowerCase().replace(/_/g,'-').replace(/^-+|-+$/g,'');
let netName='';
function showHn(){$('hn').textContent=$('hostid').checked&&idHost($('id').value.trim())?idHost($('id').value.trim()):netName;}
$('id').addEventListener('input',showHn);$('hostid').addEventListener('change',showHn);
function show(f){
  netName=f.netName;$('hostid').checked=f.hostid;
  $('id').value=f.id;$('host').value=f.host;$('port').value=f.port;$('user').value=f.user;$('pw').value='';
  $('pw').placeholder=f.pwSet?'Saved':'Not set';$('prefix').value=f.prefix;
  $('pwmtype').value=f.pwmtype;$('pwmmax').value=f.pwmmax;$('ondelay').value=f.ondelay;$('resume').checked=f.resume;$('after').value=f.after;
  $('rpin').value=f.rpin;$('rhigh').value=f.rhigh?1:0;$('ppin').value=f.ppin;$('phigh').value=f.phigh?1:0;
  showHn();
}
async function load(){try{show((await (await fetch('/api/status',{cache:'no-store'})).json()).fan);}catch(e){}}
async function save(data,what,restart){
  const r=await post('/api/fan/config',data);
  if(!r.ok){msg(r.text,false);return;}
  show(JSON.parse(r.text));msg(what+(restart?' saved. Restarting…':' saved.'),true);
}
async function saveMqtt(){
  const r=await post('/api/fan/config',{id:$('id').value.trim(),host:$('host').value.trim(),port:$('port').value,user:$('user').value.trim(),
    pw:$('pw').value,prefix:$('prefix').value.trim(),hostid:$('hostid').checked?'1':'0'});
  if(!r.ok){msg(r.text,false);return;}
  const f=JSON.parse(r.text);show(f);
  // Opened by its .local name and the name changed: follow the device there (sign-ins belong
  // to an address, so the new name asks for sign-in again), as the Network page does.
  if(location.hostname.endsWith('.local')&&location.hostname!==f.netName+'.local'){
    msg('MQTT settings saved. Moving to http://'+f.netName+'.local … you\'ll need to sign in again there.',true);
    setTimeout(()=>{location.href='http://'+f.netName+'.local/settings';},2500);
  } else msg('MQTT settings saved.',true);
}
function saveFan(){save({pwmtype:$('pwmtype').value,pwmmax:$('pwmmax').value,ondelay:$('ondelay').value,resume:$('resume').checked?'1':'0',after:$('after').value},'Fan settings');}
function savePins(){save({rpin:$('rpin').value,rhigh:$('rhigh').value,ppin:$('ppin').value,phigh:$('phigh').value},'Pins',true);}
load();
</script></body></html>)rawliteral";
