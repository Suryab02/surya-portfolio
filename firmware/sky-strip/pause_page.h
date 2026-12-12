// Pause button page, served by the board at http://sky-strip.local/pause
//
// One big button starts a 10-minute guided breathing light on the strip.
// Every pause is saved on the board (time + how long it lasted), and this page
// shows simple patterns: how many this week, how many you saw through, and
// which hours of the day they tend to come. Nothing leaves your home network.
#pragma once

const char PAUSE_PAGE[] PROGMEM = R"HTML(<!doctype html><html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><meta name="theme-color" content="#0b1d2a">
<title>Pause</title><style>
:root{--bg:#0b1d2a;--ink:#e8f3fb;--mute:#8aa6ba;--acc:#3fb6ff;--line:#22405a}
body{margin:0;background:var(--bg);color:var(--ink);font:16px/1.45 "Helvetica Neue",Helvetica,Arial,sans-serif}
main{max-width:460px;padding:24px 20px 40px}h1{font-size:15px;margin:0 0 22px;border-bottom:1px solid var(--line);padding-bottom:10px;font-weight:600}
h1 a{color:var(--mute);font-weight:400;float:right;text-decoration:none}
#go{display:block;width:100%;aspect-ratio:1;max-width:300px;margin:8px auto 0;border-radius:50%;border:2px solid var(--acc);
 background:radial-gradient(circle,#1d4f72 0,#0b1d2a 70%);color:var(--ink);font:inherit;font-size:22px;letter-spacing:.02em}
#go.on{border-color:var(--line);font-size:18px}#go{transition:transform .25s linear}
#cue{text-align:center;font-size:26px;margin:22px 0 4px;min-height:1.3em;transition:opacity .4s}
#left{text-align:center;color:var(--mute);font-size:14px;min-height:1.4em}
#stop{display:block;margin:14px auto 0;background:none;border:1px solid var(--line);color:var(--mute);font:inherit;font-size:14px;padding:10px 16px}
h2{font-size:12px;color:var(--mute);font-weight:400;margin:34px 0 10px;text-transform:uppercase;letter-spacing:.08em}
.nums{display:flex;gap:10px}.nums div{flex:1;border:1px solid var(--line);padding:12px}.nums b{display:block;font-size:26px;font-weight:600}
.nums span{font-size:12px;color:var(--mute)}
#hours{display:flex;align-items:flex-end;height:70px;gap:2px;border-bottom:1px solid var(--line)}#hours i{flex:1;background:var(--acc);min-height:1px;opacity:.85}
.hl{display:flex;justify-content:space-between;font-size:11px;color:var(--mute);margin-top:4px}
ul{list-style:none;padding:0;margin:0;font-size:14px}li{display:flex;justify-content:space-between;border-bottom:1px solid var(--line);padding:8px 0}
li span{color:var(--mute)}p.small{font-size:13px;color:var(--mute);margin:26px 0 0}
</style></head><body><main>
<h1>Pause <a href="/">‹ back</a></h1>
<button id="go">Start pause</button>
<div id="cue"></div><div id="left"></div>
<button id="stop" hidden>I'm OK now, end early</button>
<h2>Patterns</h2>
<div class="nums"><div><b id="wk">–</b><span>pauses this week</span></div><div><b id="done">–</b><span>saw it through (all time)</span></div></div>
<h2>When they come</h2><div id="hours"></div><div class="hl"><span>12 am</span><span>6 am</span><span>12 pm</span><span>6 pm</span><span>12 am</span></div>
<h2>Recent</h2><ul id="list"><li><span>No pauses yet</span></li></ul>
<p class="small">The urge usually passes within 10 to 20 minutes. Breathe in while the light grows, out while it shrinks. You can also hold the board's BOOT button for 2 seconds to start a pause. Tip: add this page to your phone's home screen for one tap.</p>
</main><script>
const $=id=>document.getElementById(id);let st=null,base=0;
for(let h=0;h<24;h++)$("hours").appendChild(document.createElement("i"));
const fmt=s=>Math.floor(s/60)+":"+String(Math.floor(s%60)).padStart(2,"0");
function show(s){st=s;base=performance.now();
 $("go").classList.toggle("on",s.active);$("go").textContent=s.active?"Breathing…":"Start pause";$("stop").hidden=!s.active;
 const log=s.log||[],now=Date.now()/1000;
 $("wk").textContent=log.filter(e=>now-e[0]<7*86400).length;
 $("done").textContent=log.filter(e=>e[1]>=s.full-5).length;
 const hs=new Array(24).fill(0);log.forEach(e=>hs[new Date(e[0]*1000).getHours()]++);const mx=Math.max(1,...hs);
 [...$("hours").children].forEach((b,i)=>b.style.height=(hs[i]/mx*100)+"%");
 $("list").innerHTML=log.length?log.slice(-8).reverse().map(e=>{const d=new Date(e[0]*1000);
  return `<li>${d.toLocaleDateString([],{weekday:"short",day:"numeric",month:"short"})}, ${d.toLocaleTimeString([],{hour:"numeric",minute:"2-digit"})}<span>${e[1]>=s.full-5?"saw it through":fmt(e[1])+" min"}</span></li>`}).join(""):"<li><span>No pauses yet</span></li>"}
function tick(){if(!st)return;
 if(st.active){const t=st.elapsed+(performance.now()-base)/1000,left=st.full-t;
  if(left<=0){load();return}
  const c=t%10,u=c<4?c/4:1-(c-4)/6,lv=.5-.5*Math.cos(u*Math.PI);
  $("go").style.transform="scale("+(.8+.2*lv)+")";
  $("cue").textContent=c<4?"Breathe in":"Breathe out";$("left").textContent=fmt(left)+" left"}
 else{$("go").style.transform="";$("cue").textContent="";$("left").textContent=""}}
const load=()=>fetch("/pause/status").then(r=>r.json()).then(show).catch(()=>{$("left").textContent="Can't reach the strip"});
$("go").onclick=()=>{if(!st||!st.active)fetch("/pause/start",{method:"POST",headers:{"X-Sky":"1"}}).then(r=>r.json()).then(show)};
$("stop").onclick=()=>fetch("/pause/stop",{method:"POST",headers:{"X-Sky":"1"}}).then(r=>r.json()).then(show);
load();setInterval(tick,250);setInterval(load,15000);
</script></body></html>)HTML";
