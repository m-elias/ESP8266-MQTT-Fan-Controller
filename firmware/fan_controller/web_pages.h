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
    <div class="status-item sp"><span>Speed</span><span id="speed">…</span></div>
    <div class="status-item sp"><span>Output</span><span id="pwm">…</span></div>
    <div class="status-item"><span>Power</span><span id="power">…</span></div>
    <div class="status-item"><span>Mode</span><span id="mode">…</span></div>
    <div class="status-item"><span>Outside</span><span id="out">…</span></div>
    <p class="hint" id="note"></p>
    <div class="btn-row" style="margin-top:12px">
      <button class="touch-button" onclick="send({run:1})">Start</button>
      <button class="touch-button secondary" onclick="send({run:0})">Stop</button>
    </div>
    <div class="form-group sp" style="margin-top:12px"><label for="sp">Speed (%)</label>
      <input type="number" id="sp" min="0" max="100" step="1" inputmode="numeric"></div>
    <button class="touch-button sp" onclick="send({speed:$('sp').value})">Set speed</button>
    <p class="hint">The same commands as over MQTT. While the broker is connected they are also saved there, so they are what the fan comes back to after a restart. Starting, stopping or setting the speed by hand against an automatic mode puts the mode on Manual.</p>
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
  if(!f.hasSpeed)document.querySelectorAll('.sp').forEach(e=>e.style.display='none');
  $('run').innerHTML=f.run==1?'<span class="badge ok">Running</span>':f.run==2?'<span class="badge warn">Starting</span>':'<span class="badge">Stopped</span>';
  $('waitL').textContent=f.run==1?'Delay after a stop':'Waiting to start';
  $('wait').textContent=f.run==1||f.wait>0?f.wait+' s':'—';
  $('speed').textContent=f.speed+' %';$('pwm').textContent=f.pwm+(f.pwmtype==0?' (×2 Hz)':' / 1023');
  $('power').textContent=f.kw===null?'reading '+f.power:f.kw+' kW (reading '+f.power+')';
  $('mode').textContent=['Manual','Warming','Cooling','Drying'][f.mode]+(f.mode==1||f.mode==2?', '+f.trigger+' °C':'');
  $('out').textContent=(f.outT===null?'—':f.outT+' °C')+(f.outH===null?'':', '+f.outH+' %');
  $('note').textContent=f.note;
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
refresh();setInterval(refresh,2000);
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
    <div class="form-group sp"><label for="pwmtype">Speed output</label>
      <select id="pwmtype"><option value="0">Frequency (inverter input)</option><option value="1">Analog (duty cycle)</option></select></div>
    <div class="form-group sp"><label for="pwmmax">Output at 100 % speed</label><input type="number" id="pwmmax" min="0" max="1023" inputmode="numeric">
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
    )rawliteral" H2 R"rawliteral(Automatic modes</h2>
    <div class="form-group"><label for="mode">Mode</label>
      <select id="mode"><option value="0">Manual</option><option value="1">Warming: run when it's warmer outside</option><option value="2">Cooling: run when it's colder outside</option></select></div>
    <div class="form-group"><label for="trigger">Trigger temperature (°C)</label><input type="number" id="trigger" min="-40" max="50" step="0.5">
      <p class="hint">Warming and cooling start and stop half a degree either side of this.</p></div>
    <div class="form-group sp"><label for="dfac">Drying speed factor</label><input type="number" id="dfac" min="0" max="100" inputmode="numeric">
      <p class="hint">Drying sets the speed only: this times how much water the outside air can still take up (g/m³), within the two speeds below. Start the fan yourself.</p></div>
    <div class="form-group sp"><label for="dmin">Drying: lowest speed (%)</label><input type="number" id="dmin" min="0" max="100" inputmode="numeric"></div>
    <div class="form-group sp"><label for="dmax">Drying: highest speed (%)</label><input type="number" id="dmax" min="0" max="100" inputmode="numeric"></div>
    <div class="form-group"><label for="ttop">Outdoor temperature topic (°C)</label><input type="text" id="ttop" autocapitalize="none" autocorrect="off" maxlength="80"></div>
    <div class="form-group"><label for="htop">Outdoor humidity topic (%)</label><input type="text" id="htop" autocapitalize="none" autocorrect="off" maxlength="80">
      <p class="hint">The fan keeps doing what it was when these stop for 30 minutes or MQTT is away.</p></div>
    <button class="touch-button" onclick="saveAuto()">Save</button>
  </div>
  <div class="card">
    )rawliteral" H2 R"rawliteral(Home Assistant and power</h2>
    <label class="row" style="justify-content:space-between;cursor:pointer;margin:10px 0">
      <span>Show this fan in Home Assistant</span><input type="checkbox" id="ha" style="width:28px;height:28px;flex:none"></label>
    <p class="hint">It appears there by itself, under its client ID, if Home Assistant uses the same broker.</p>
    <div class="form-group"><label for="kwz">Power reading with the fan off</label><input type="number" id="kwz" min="0" max="1023" inputmode="numeric"></div>
    <div class="form-group"><label for="kwd">Power reading per kW</label><input type="number" id="kwd" min="0" max="10000" step="0.01">
      <p class="hint">0 = this fan has no power sensor. kW = (reading − reading when off) ÷ this.</p></div>
    <button class="touch-button" onclick="saveHa()">Save</button>
  </div>
  <div class="card">
    )rawliteral" H2 R"rawliteral(Pins</h2>
    <div class="form-group"><label for="rpin">Relay pin (GPIO)</label><select id="rpin"></select></div>
    <div class="form-group"><label for="rhigh">Relay switches on when the pin is</label>
      <select id="rhigh"><option value="1">High</option><option value="0">Low</option></select></div>
    <div class="form-group sp"><label for="ppin">Speed pin (GPIO)</label><select id="ppin"></select></div>
    <div class="form-group sp"><label for="phigh">Analog output is on when the pin is</label>
      <select id="phigh"><option value="1">High</option><option value="0">Low</option></select></div>
    <p class="hint"><span class="sp">NodeMCU labels: GPIO 12 = D6, 13 = D7, 14 = D5, 5 = D1, 4 = D2, 15 = D8. </span>Saving changes here restarts the controller, which switches the fan off for a moment.</p>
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
function show(f){
  if(!f.hasSpeed)document.querySelectorAll('.sp').forEach(e=>e.style.display='none');
  if(!$('rpin').options.length)for(const p of f.pins)for(const s of ['rpin','ppin'])$(s).add(new Option('GPIO '+p,p));
  if(f.hasSpeed&&$('mode').options.length<4)$('mode').add(new Option('Drying: speed follows the outside air',3));
  for(const k of ['mode','trigger','dfac','dmin','dmax','ttop','htop','kwz','kwd'])$(k).value=f[k];
  $('ha').checked=f.ha;
  $('id').value=f.id;$('host').value=f.host;$('port').value=f.port;$('user').value=f.user;$('pw').value='';
  $('pw').placeholder=f.pwSet?'Saved':'Not set';$('prefix').value=f.prefix;
  $('pwmtype').value=f.pwmtype;$('pwmmax').value=f.pwmmax;$('ondelay').value=f.ondelay;$('resume').checked=f.resume;$('after').value=f.after;
  $('rpin').value=f.rpin;$('rhigh').value=f.rhigh?1:0;$('ppin').value=f.ppin;$('phigh').value=f.phigh?1:0;
}
async function load(){try{show((await (await fetch('/api/status',{cache:'no-store'})).json()).fan);}catch(e){}}
async function save(data,what,restart){
  const r=await post('/api/fan/config',data);
  if(!r.ok){msg(r.text,false);return;}
  show(JSON.parse(r.text));msg(what+(restart?' saved. Restarting…':' saved.'),true);
}
function saveMqtt(){save({id:$('id').value.trim(),host:$('host').value.trim(),port:$('port').value,user:$('user').value.trim(),pw:$('pw').value,prefix:$('prefix').value.trim()},'MQTT settings');}
function saveFan(){save({pwmtype:$('pwmtype').value,pwmmax:$('pwmmax').value,ondelay:$('ondelay').value,resume:$('resume').checked?'1':'0',after:$('after').value},'Fan settings');}
function saveAuto(){const d={};for(const k of ['mode','trigger','dfac','dmin','dmax','ttop','htop'])d[k]=$(k).value.trim();save(d,'Automatic modes');}
function saveHa(){save({ha:$('ha').checked?'1':'0',kwz:$('kwz').value,kwd:$('kwd').value},'Home Assistant and power');}
function savePins(){save({rpin:$('rpin').value,rhigh:$('rhigh').value,ppin:$('ppin').value,phigh:$('phigh').value},'Pins',true);}
load();
</script></body></html>)rawliteral";
