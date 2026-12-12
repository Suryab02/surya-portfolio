// Screen + music sync page, served by the board at http://sky-strip.local/sync
//
// The browser records the screen (and its sound) with getDisplayMedia, works
// out a colour for every LED from the screen's top and side edges, makes the
// brightness jump with the bass, and streams 60 RGB triples to the board over
// a WebSocket on port 81. Nothing leaves your home network.
//
// Browsers only allow screen recording on secure pages. This page is plain
// http (it lives on the board), so Chrome needs one setting, explained on the
// page itself when it is missing.
#pragma once

const char SYNC_PAGE[] PROGMEM = R"HTML(<!doctype html><html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Sky Strip sync</title><style>
:root{--ink:#111;--mute:#6E6E73;--acc:#FF4F00}
body{margin:0;background:#fff;color:var(--ink);font:16px/1.45 "Helvetica Neue",Helvetica,Arial,sans-serif}
main{max-width:520px;padding:24px 20px}h1{font-size:15px;margin:0 0 18px;border-bottom:1px solid var(--ink);padding-bottom:10px}
h1 a{color:var(--mute);font-weight:400;float:right;text-decoration:none}
button.big{width:100%;font:inherit;font-size:18px;padding:18px;border:1px solid var(--ink);background:var(--ink);color:#fff;text-align:left}
button.big.stop{background:#fff;color:var(--ink)}
.seg{display:flex;margin-top:8px}.seg button{flex:1;font:inherit;font-size:14px;padding:12px 8px;border:1px solid var(--ink);background:#fff;color:var(--ink);text-align:left}
.seg button+button{border-left:0}.seg button.on{background:var(--ink);color:#fff}
label{display:block;font-size:12px;color:var(--mute);margin:22px 0 6px}input[type=range]{width:100%;accent-color:var(--acc)}
#bar{display:flex;height:22px;margin-top:22px;border:1px solid var(--ink)}#bar i{flex:1}
#st{font-size:13px;color:var(--mute);margin:10px 0 0;min-height:1.4em}
.note{border:1px solid var(--acc);padding:14px 16px;margin:0 0 20px;font-size:14px}.note b{display:block;margin-bottom:6px}
.note ol{margin:8px 0 0;padding-left:20px}.note code{background:#f2f2f2;padding:1px 4px;word-break:break-all}
p.small{font-size:13px;color:var(--mute);margin:18px 0 0}
</style></head><body><main>
<h1>Screen + music sync <a href="/">‹ back</a></h1>
<div class="note" id="flag" hidden><b>One-time Chrome setting (2 min)</b>
Chrome only allows screen recording on secure pages. Tell it this page is OK:
<ol><li>Copy this address: <code>chrome://flags/#unsafely-treat-insecure-origin-as-secure</code> and paste it in a new tab.</li>
<li>In the box, paste: <code id="origins"></code></li>
<li>Set it to <b>Enabled</b>, then press <b>Relaunch</b>.</li>
<li>Come back to this page.</li></ol></div>
<button class="big" id="go">Start sync</button>
<p id="st"></p>
<div id="bar"></div>
<label>What drives the lights</label>
<div class="seg" id="mix"><button data-v="both">Screen + music</button><button data-v="screen">Screen only</button><button data-v="music">Music only</button></div>
<label for="bass">Beat strength</label><input id="bass" type="range" min="0" max="100" value="70">
<label for="lv">Brightness</label><input id="lv" type="range" min="10" max="100" value="85">
<label>Where the strip starts (seen from your chair)</label>
<div class="seg" id="side"><button data-v="right">Top right</button><button data-v="left">Top left</button></div>
<label for="top">LEDs across the top (the rest go down the side)</label><input id="top" type="range" min="20" max="60" value="48">
<p class="small">When Chrome asks what to share: pick <b>Entire screen</b> and switch on <b>Also share system audio</b> (for Spotify, VLC, any app), or pick a <b>Chrome tab</b> with <b>Also share tab audio</b> (YouTube, Spotify web). Keep this page in its own small window, not a background tab, so it keeps running. Netflix, Prime and Hotstar block screen recording: there the lights follow the sound only.</p>
</main><script>
const N=60,$=id=>document.getElementById(id);
const opt={mix:"both",side:"right",top:48,bass:.7,lv:.85};
try{Object.assign(opt,JSON.parse(localStorage.syncOpt||"{}"))}catch(e){}
const save=()=>{try{localStorage.syncOpt=JSON.stringify(opt)}catch(e){}};
function seg(id,key){const bs=[...$(id).children];const show=()=>bs.forEach(b=>b.classList.toggle("on",b.dataset.v===opt[key]));
 bs.forEach(b=>b.onclick=()=>{opt[key]=b.dataset.v;save();show()});show()}
seg("mix","mix");seg("side","side");
for(const[k,s]of[["bass",100],["lv",100],["top",1]]){$(k).value=opt[k]*s;$(k).oninput=()=>{opt[k]=$(k).value/s;save()}}
for(let i=0;i<N;i++)$("bar").appendChild(document.createElement("i"));
const cells=[...$("bar").children];
if(!window.isSecureContext||!navigator.mediaDevices||!navigator.mediaDevices.getDisplayMedia){
 $("flag").hidden=false;$("origins").textContent="http://sky-strip.local,http://"+location.hostname;$("go").disabled=true}

// ---- connection to the board
let ws=null,wsOk=false;
function connect(){ws=new WebSocket("ws://"+location.hostname+":81/");ws.binaryType="arraybuffer";
 ws.onopen=()=>{wsOk=true};ws.onclose=()=>{wsOk=false;if(running)setTimeout(connect,1000)};ws.onerror=()=>{}}

// ---- capture
let stream=null,running=false,video=null,ac=null,an=null,freq=null,timer=null;
const cv=document.createElement("canvas");cv.width=64;cv.height=36;const cx=cv.getContext("2d",{willReadFrequently:true});
const out=new Float32Array(N*3),frame=new Uint8Array(N*3);
let bassAvg=0,bassPeak=1e-6,pulse=0,hueT=0;

// Region of the 64x36 picture that LED i looks at (left/top/width/height).
function region(i){const top=Math.round(opt.top),W=64,H=36,d=6;
 if(i<top){let u=top>1?i/(top-1):0;if(opt.side==="right")u=1-u;const x=Math.min(W-4,Math.round(u*(W-4)));return[x,0,4,d]}
 const side=N-top;let v=side>1?(i-top)/(side-1):0;const y=Math.min(H-3,Math.round(v*(H-3)));
 const x=opt.side==="right"?0:W-d;return[x,y,d,3]}

function hsl(h,s,l){const a=s*Math.min(l,1-l),f=n=>{const k=(n+h*12)%12;return l-a*Math.max(-1,Math.min(k-3,9-k,1))};return[f(0)*255,f(8)*255,f(4)*255]}

function tick(){
 if(!running)return;
 // music: bass energy relative to its recent level -> 0..1 pulse
 let bass=0,beat=0;
 if(an){an.getByteFrequencyData(freq);const hz=ac.sampleRate/an.fftSize;let s=0,c=0;
  for(let k=Math.max(1,Math.floor(30/hz));k<=Math.ceil(160/hz);k++){s+=freq[k];c++}
  bass=c?s/c/255:0;bassAvg=bassAvg*.96+bass*.04;bassPeak=Math.max(bassPeak*.995,bass);
  beat=Math.max(0,(bass-bassAvg*1.05)/Math.max(.05,bassPeak-bassAvg*1.05));
  pulse=Math.max(beat,pulse*.82)}
 const useScreen=opt.mix!=="music"&&video&&video.videoWidth>0,useMusic=opt.mix!=="screen"&&an;
 let img=null,lum=0;
 if(useScreen){cx.drawImage(video,0,0,64,36);img=cx.getImageData(0,0,64,36).data}
 hueT+=.0015+pulse*.01;
 for(let i=0;i<N;i++){let r=0,g=0,b=0;
  if(img){const[x0,y0,w,h]=region(i);let n=0;
   for(let y=y0;y<y0+h;y++)for(let x=x0;x<x0+w;x++){const p=(y*64+x)*4;r+=img[p];g+=img[p+1];b+=img[p+2];n++}
   r/=n;g/=n;b/=n;
   // push colours a little more vivid, they look washed out on a wall
   const m=(r+g+b)/3;r=m+(r-m)*1.5;g=m+(g-m)*1.5;b=m+(b-m)*1.5;lum+=m}
  out[i*3]=r;out[i*3+1]=g;out[i*3+2]=b}
 const dark=!img||lum/N<8;
 for(let i=0;i<N;i++){let r=out[i*3],g=out[i*3+1],b=out[i*3+2];
  if(dark&&useMusic){[r,g,b]=hsl((hueT+i/N*.6)%1,1,.5)}       // black screen: music colours
  let k=1;if(useMusic){const base=dark?.15:.45;k=base+(1-base)*Math.min(1,pulse*opt.bass*1.6)+(1-opt.bass)*.4}
  k*=opt.lv;
  for(const[j,v]of[[0,r],[1,g],[2,b]]){const t=Math.max(0,Math.min(255,v*k));
   frame[i*3+j]=Math.round(frame[i*3+j]*.35+t*.65)}}   // light smoothing so it doesn't flicker
 for(let i=0;i<N;i++)cells[opt.side==="right"?N-1-i:i].style.background=`rgb(${frame[i*3]},${frame[i*3+1]},${frame[i*3+2]})`;
 if(wsOk&&ws.bufferedAmount===0)ws.send(frame);
 $("st").textContent=(wsOk?"Connected to strip":"Connecting to strip…")+" · "+(img?"screen ✓":"no screen")+" · "+(an?"sound ✓":"no sound");
}

// A worker keeps the timer running when this window isn't focused.
const worker=new Worker(URL.createObjectURL(new Blob(["setInterval(()=>postMessage(0),33)"],{type:"text/javascript"})));
worker.onmessage=tick;worker.postMessage(0);

async function start(){
 try{stream=await navigator.mediaDevices.getDisplayMedia({video:{frameRate:30,width:640},audio:{echoCancellation:false,noiseSuppression:false,autoGainControl:false},systemAudio:"include",selfBrowserSurface:"exclude"})}
 catch(e){$("st").textContent="Sharing was cancelled.";return}
 running=true;$("go").textContent="Stop sync";$("go").classList.add("stop");
 video=document.createElement("video");video.muted=true;video.srcObject=stream;video.play().catch(()=>{});
 if(stream.getAudioTracks().length){ac=new AudioContext();const src=ac.createMediaStreamSource(new MediaStream(stream.getAudioTracks()));
  an=ac.createAnalyser();an.fftSize=2048;an.smoothingTimeConstant=.5;src.connect(an);freq=new Uint8Array(an.frequencyBinCount)}
 stream.getVideoTracks()[0].onended=stop;connect()}
function stop(){running=false;if(stream)stream.getTracks().forEach(t=>t.stop());if(ac)ac.close();an=null;ac=null;video=null;stream=null;
 if(ws){ws.onclose=null;ws.close()}wsOk=false;$("go").textContent="Start sync";$("go").classList.remove("stop");$("st").textContent="Stopped. The strip goes back to its normal mode.";
 cells.forEach(c=>c.style.background="")}
$("go").onclick=()=>running?stop():start();
</script></body></html>)HTML";
