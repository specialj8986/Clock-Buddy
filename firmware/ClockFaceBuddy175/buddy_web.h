#pragma once
// The settings page served on the ClockBuddy-Setup network (http://192.168.4.1).
// It loads /settings.json, posts the changes to /save, sets the clock from the
// phone's own time (/settime), shows the live noise level (/noise) and can save a
// Wi-Fi network (/savewifi).

static const char kSettingsPage[] = R"HTML(<!doctype html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Clock Buddy</title>
<style>
body{font-family:-apple-system,system-ui,sans-serif;margin:0;background:#f6f1ec;color:#2a1a16}
header{background:#7a1e1c;color:#fff;padding:16px 20px}h1{margin:0;font-size:22px}
main{padding:8px 14px 0;max-width:560px;margin:auto}
section{background:#fff;border-radius:12px;padding:14px 16px;margin:12px 0;box-shadow:0 1px 3px #0002}
h2{font-size:17px;margin:0 0 8px}
label{display:block;font-size:14px;margin:10px 0 4px;color:#6a5550}
input,select{font-size:16px;padding:9px;border:1px solid #d8cfc9;border-radius:8px;width:100%;box-sizing:border-box;background:#fff;color:#2a1a16}
input[type=range]{padding:0}
.row{display:flex;gap:10px}.row>div{flex:1}
.days{display:flex;flex-wrap:wrap;gap:6px}
.days label{display:flex;align-items:center;gap:4px;margin:0;padding:6px 9px;border:1px solid #d8cfc9;border-radius:8px;color:#2a1a16}
.days input{width:auto;margin:0}
.item{display:flex;gap:6px;margin:8px 0;flex-wrap:wrap}
.item .t{flex:0 0 112px}.item .m{flex:0 0 134px}.item .x{flex:1 1 100%}
.bd .d{flex:0 0 150px}.bd .n{flex:1}
.al{border-top:1px solid #eee;padding-top:8px}.al .on{flex:0 0 auto;display:flex;align-items:center;gap:6px;margin:0;font-weight:600;color:#2a1a16}
.al .on input{width:auto;margin:0}.al .t{flex:1}.al .days{flex:1 1 100%}
button{font-size:16px;padding:11px 14px;border:0;border-radius:9px;background:#d99a26;color:#2a1a16;font-weight:600}
button.s{background:#eee;font-weight:500;padding:9px 12px}
.item button{flex:0 0 auto}
.save{position:sticky;bottom:0;background:#f6f1ec;padding:10px 0 14px}
.save button{width:100%;background:#7a1e1c;color:#fff;font-size:18px}
small{color:#8a7570}#msg{text-align:center;font-weight:600;min-height:22px;margin-bottom:6px}
</style></head><body>
<header><h1>Clock Buddy settings</h1></header>
<main>
<section><h2>Clock</h2>
<button onclick="setTime()">Set clock to this phone's time</button>
<label>Time zone</label><select id="tz"></select></section>

<section><h2>Names</h2>
<label>Teacher's name</label><input id="teacher" maxlength="39">
<label>Class or room</label><input id="cls" maxlength="39">
<small>In any message, {teacher} and {class} are replaced by these names.</small></section>

<section><h2>Awake hours</h2>
<div class="row"><div><label>Wakes at</label><input type="time" id="wake"></div>
<div><label>Sleeps at</label><input type="time" id="sleep"></div></div>
<small>His screen is off while he sleeps. A tap wakes him for a minute.</small></section>

<section><h2>Alarms</h2>
<small>Up to 6. An alarm rings even at night and lights up his screen. Tap him to stop it; hold him to snooze 9 minutes. You can also set them on the clock: hold his face, then tap Alarm.</small>
<div id="alarms"></div></section>

<section><h2>School-day announcements</h2>
<label>School days</label><div class="days" id="days"></div>
<label>Announcements (time, how he looks, message)</label>
<div id="sched"></div><button class="s" onclick="addSched()">+ Add announcement</button></section>

<section><h2>Birthdays</h2>
<small>On the day: a party hat, confetti, and a happy-birthday wish every 15 minutes.</small>
<div id="bday"></div><button class="s" onclick="addBday()">+ Add birthday</button></section>

<section><h2>Sound and screen</h2>
<label>Volume: <b id="volv"></b></label><input type="range" id="vol" min="0" max="100">
<label>Brightness: <b id="brightv"></b></label><input type="range" id="bright" min="20" max="255">
<small>Lower brightness is kinder to the screen over the years.</small>
<label>Face turned (if he is mounted sideways)</label>
<select id="rot"><option value="0">Upright</option><option value="90">Turned 90&deg;</option>
<option value="180">Upside down</option><option value="270">Turned 270&deg;</option></select></section>

<section><h2>Noise meter</h2>
<p>Live level: <b id="live">&ndash;</b> dB <small>(talk, then stay quiet, to see the range)</small></p>
<div class="row"><div><label>Worried above</label><input type="number" id="worried" min="-80" max="0"></div>
<div><label>&ldquo;Shh&rdquo; above</label><input type="number" id="loud" min="-80" max="0"></div></div>
<label>Quiet minutes before he celebrates</label><input type="number" id="praise" min="1" max="60">
<small>Higher numbers = the room can be louder before he reacts.</small></section>

<section><h2>Shake</h2>
<label>How hard a shake must be to make him dizzy (g)</label><input type="number" id="shake" step="0.1" min="0.3" max="3"></section>

<section><h2>Wi-Fi (optional)</h2>
<small>A Wi-Fi network lets him also check the time over the internet. He restarts after saving.</small>
<input id="ssid" placeholder="Wi-Fi name" style="margin-top:8px"><input id="pass" type="password" placeholder="Wi-Fi password" style="margin:8px 0">
<button class="s" onclick="saveWifi()">Save Wi-Fi and restart</button></section>

<section><h2>Start over</h2>
<button class="s" onclick="if(confirm('Put every setting back to how it came?'))post('/reset',{}).then(load)">Reset all settings</button></section>

<div class="save"><div id="msg"></div><button onclick="save()">Save settings</button></div>
</main>
<script>
const TZ=[["Pacific","PST8PDT,M3.2.0,M11.1.0"],["Mountain","MST7MDT,M3.2.0,M11.1.0"],["Arizona","MST7"],
["Central","CST6CDT,M3.2.0,M11.1.0"],["Eastern","EST5EDT,M3.2.0,M11.1.0"],["Alaska","AKST9AKDT,M3.2.0,M11.1.0"],["Hawaii","HST10"]];
const MOODS=["Happy","Talking","Celebrating","Surprised","Thinking"];
const DAYS=["Sun","Mon","Tue","Wed","Thu","Fri","Sat"];
const $=id=>document.getElementById(id);
function opt(sel,v,t){const o=document.createElement("option");o.value=v;o.textContent=t;sel.appendChild(o);}
function say(t){$("msg").textContent=t;setTimeout(()=>{if($("msg").textContent==t)$("msg").textContent=""},4000);}
function post(url,data){return fetch(url,{method:"POST",body:new URLSearchParams(data)}).then(r=>r.text());}
function addSched(t="08:00",m=1,x=""){
 const d=document.createElement("div");d.className="item";
 d.innerHTML='<input type="time" class="t"><select class="m"></select><button class="s">&#10005;</button><input class="x" maxlength="70" placeholder="What he says">';
 MOODS.forEach((n,i)=>opt(d.querySelector(".m"),i,n));
 d.querySelector(".t").value=t;d.querySelector(".m").value=m;d.querySelector(".x").value=x;
 d.querySelector("button").onclick=()=>d.remove();$("sched").appendChild(d);}
function addBday(md="",n=""){
 const d=document.createElement("div");d.className="item bd";
 d.innerHTML='<input type="date" class="d"><input class="n" maxlength="31" placeholder="Name"><button class="s">&#10005;</button>';
 if(md)d.querySelector(".d").value="2000-"+md;d.querySelector(".n").value=n;
 d.querySelector("button").onclick=()=>d.remove();$("bday").appendChild(d);}
function addAlarm(a,i){
 const d=document.createElement("div");d.className="item al";
 d.innerHTML='<label class="on"><input type="checkbox" class="o">Alarm '+(i+1)+'</label><input type="time" class="t"><input class="x" maxlength="31" placeholder="What he says (optional)"><div class="days"></div>';
 d.querySelector(".o").checked=a.on==1;d.querySelector(".t").value=a.t;d.querySelector(".x").value=a.x;
 DAYS.forEach((n,k)=>{const l=document.createElement("label");l.innerHTML='<input type="checkbox">'+n;
  l.firstChild.checked=a.d[k]=="1";d.querySelector(".days").appendChild(l);});
 $("alarms").appendChild(d);}
function load(){fetch("/settings.json").then(r=>r.json()).then(s=>{
 $("teacher").value=s.teacher;$("cls").value=s.cls;$("wake").value=s.wake;$("sleep").value=s.sleep;
 $("days").innerHTML="";DAYS.forEach((n,i)=>{const l=document.createElement("label");
  l.innerHTML='<input type="checkbox">'+n;l.firstChild.checked=s.days[i]=="1";$("days").appendChild(l);});
 $("vol").value=s.vol;$("bright").value=s.bright;$("rot").value=s.rot;$("worried").value=s.worried;
 $("loud").value=s.loud;$("praise").value=s.praise;$("shake").value=s.shake;
 const tz=$("tz");tz.innerHTML="";TZ.forEach(z=>opt(tz,z[1],z[0]));
 if(!TZ.some(z=>z[1]==s.tz))opt(tz,s.tz,"Custom ("+s.tz+")");tz.value=s.tz;
 $("sched").innerHTML="";s.sched.forEach(e=>addSched(e.t,e.m,e.x));
 $("bday").innerHTML="";s.bday.forEach(e=>addBday(e.d,e.n));
 $("alarms").innerHTML="";s.alarms.forEach(addAlarm);
 $("volv").textContent=s.vol;$("brightv").textContent=s.bright;});}
$("vol").oninput=()=>$("volv").textContent=$("vol").value;
$("bright").oninput=()=>$("brightv").textContent=$("bright").value;
function save(){
 const sched=[...$("sched").children].map(d=>d.querySelector(".t").value+"|"+d.querySelector(".m").value+"|"+d.querySelector(".x").value.replace(/[|\n]/g," ")).join("\n");
 const bday=[...$("bday").children].filter(d=>d.querySelector(".d").value).map(d=>d.querySelector(".d").value.slice(5)+"|"+d.querySelector(".n").value.replace(/[|\n]/g," ")).join("\n");
 const alarms=[...$("alarms").children].map(d=>(d.querySelector(".o").checked?"1":"0")+"|"+(d.querySelector(".t").value||"07:00")+"|"+[...d.querySelector(".days").querySelectorAll("input")].map(c=>c.checked?"1":"0").join("")+"|"+d.querySelector(".x").value.replace(/[|\n]/g," ")).join("\n");
 const days=[...$("days").querySelectorAll("input")].map(c=>c.checked?"1":"0").join("");
 post("/save",{teacher:$("teacher").value,cls:$("cls").value,wake:$("wake").value,sleep:$("sleep").value,days,
  vol:$("vol").value,bright:$("bright").value,rot:$("rot").value,worried:$("worried").value,loud:$("loud").value,
  praise:$("praise").value,shake:$("shake").value,tz:$("tz").value,sched,bday,alarms}).then(t=>{say(t);load();}).catch(()=>say("Could not reach him. Still joined to ClockBuddy-Setup?"));}
function setTime(){fetch("/settime?epoch="+Math.floor(Date.now()/1000)).then(()=>say("Clock set!"));}
function saveWifi(){if(!$("ssid").value)return say("Type the Wi-Fi name first.");
 post("/savewifi",{ssid:$("ssid").value,pass:$("pass").value}).then(()=>say("Saved. He is restarting."));}
setInterval(()=>fetch("/noise").then(r=>r.text()).then(t=>$("live").textContent=t).catch(()=>{}),1000);
load();
</script></body></html>)HTML";
