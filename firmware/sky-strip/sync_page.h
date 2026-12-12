// Movie / music sync page, served by the board at http://sky-strip.local/sync
//
// One button. The browser records the chosen tab or screen with its sound
// (getDisplayMedia) and streams 60 RGB triples to the board over a WebSocket
// on port 81. Nothing leaves your home network.
//
//   Film  (default): the whole strip shows ONE calm colour, the overall colour
//         of the film, changing smoothly; it glows brighter in loud moments
//         and flares on big hits. Netflix, Prime and Hotstar block the
//         picture (it arrives black), so there the strip keeps a warm glow and
//         follows the sound only.
//   Music: the strip pulses on every beat in one slowly changing colour.
//
// Browsers only allow screen recording on secure pages. This page is plain
// http (it lives on the board), so Chrome needs one setting, explained on the
// page itself when it is missing.
#pragma once

const char SYNC_PAGE[] PROGMEM = R"HTML(<!doctype html><html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Sky Strip sync</title><style>
:root{--ink:#111;--mute:#6E6E73;--acc:#FF4F00}
body{margin:0;background:#fff;color:var(--ink);font:16px/1.45 "Helvetica Neue",Helvetica,Arial,sans-serif}
main{max-width:460px;padding:24px 20px}h1{font-size:15px;margin:0 0 18px;border-bottom:1px solid var(--ink);padding-bottom:10px}
h1 a{color:var(--mute);font-weight:400;float:right;text-decoration:none}
.seg{display:flex}.seg button{flex:1;font:inherit;padding:14px 10px;border:1px solid var(--ink);background:#fff;color:var(--ink);text-align:left}
.seg button+button{border-left:0}.seg button.on{background:var(--ink);color:#fff}.seg small{display:block;font-size:12px;opacity:.7}
#go{width:100%;margin-top:14px;font:inherit;font-size:20px;padding:20px;border:1px solid var(--ink);background:var(--ink);color:#fff;text-align:left}
#go.stop{background:#fff;color:var(--ink)}
#sw{height:56px;margin-top:14px;border:1px solid var(--ink);background:#000;transition:background .15s}
#st{font-size:14px;margin:10px 0 0;min-height:1.4em}
label{display:block;font-size:12px;color:var(--mute);margin:22px 0 6px}input[type=range]{width:100%;accent-color:var(--acc)}
.note{border:1px solid var(--acc);padding:14px 16px;margin:0 0 20px;font-size:14px}.note b{display:block;margin-bottom:6px}
.note ol{margin:8px 0 0;padding-left:20px}.note code{background:#f2f2f2;padding:1px 4px;word-break:break-all}
p.small{font-size:13px;color:var(--mute);margin:20px 0 0}
</style></head><body><main>
<h1>Movie &amp; music sync <a href="/">‹ back</a></h1>
<div class="note" id="flag" hidden><b>One-time Chrome setting (2 min)</b>
<ol><li>Open a new tab and paste: <code>chrome://flags/#unsafely-treat-insecure-origin-as-secure</code></li>
<li>In the box, paste: <code id="origins"></code></li>
<li>Set it to <b>Enabled</b>, press <b>Relaunch</b>, then come back here.</li></ol></div>
<div class="seg" id="mode"><button data-v="film">Film<small>calm, one colour</small></button><button data-v="music">Music<small>pulses on the beat</small></button></div>
<button id="go">Start</button>
<div id="sw"></div>
<p id="st"></p>
<label for="lv">Brightness</label><input id="lv" type="range" min="10" max="100" value="100">
<p class="small">Press Start, pick the <b>tab</b> playing your film or music (for Spotify, the <b>open.spotify.com</b> tab) and switch on <b>Also share tab audio</b>. For the Spotify or Netflix app, pick <b>Entire screen</b> and switch on <b>Also share system audio</b>. Netflix, Prime and Hotstar block the picture, so there the strip glows warm and follows the sound.</p>
</main><script>
const N=60,W=48,H=27,$=id=>document.getElementById(id);
const opt={mode:"film",lv:1};
try{Object.assign(opt,JSON.parse(localStorage.sync2||"{}"))}catch(e){}
const save=()=>{try{localStorage.sync2=JSON.stringify(opt)}catch(e){}};
const mb=[...$("mode").children],showMode=()=>mb.forEach(b=>b.classList.toggle("on",b.dataset.v===opt.mode));
mb.forEach(b=>b.onclick=()=>{opt.mode=b.dataset.v;save();showMode()});showMode();
$("lv").value=opt.lv*100;$("lv").oninput=()=>{opt.lv=$("lv").value/100;save()};
if(!window.isSecureContext||!navigator.mediaDevices||!navigator.mediaDevices.getDisplayMedia){
 $("flag").hidden=false;$("origins").textContent="http://sky-strip.local,http://"+location.hostname;$("go").disabled=true}

// ---- connection to the board
let ws=null,wsOk=false;
let key="";
function connect(){if(!key){fetch("/status").then(r=>r.json()).then(s=>{key=s.key||"-";connect()}).catch(()=>setTimeout(connect,1000));return}
ws=new WebSocket("ws://"+location.hostname+":81/?k="+key);ws.binaryType="arraybuffer";
 ws.onopen=()=>{wsOk=true};ws.onclose=()=>{wsOk=false;if(running)setTimeout(connect,1000)};ws.onerror=()=>{}}

// ---- picture: overall colour of the moving part of the screen (the film)
const cv=document.createElement("canvas");cv.width=W;cv.height=H;const cx=cv.getContext("2d",{willReadFrequently:true});
const act=new Float32Array(W*H),prevL=new Float32Array(W*H),box=[0,0,W,H];let seen=false,gotFrame=false;
const lum=(d,p)=>d[p]*.3+d[p+1]*.59+d[p+2]*.11;
function filmColour(){
 const d=cx.getImageData(0,0,W,H).data,first=!seen;seen=true;
 for(let k=0;k<W*H;k++){const l=lum(d,k*4);if(!first)act[k]=act[k]*.94+Math.abs(l-prevL[k])*.06;prevL[k]=l}
 const rows=new Array(H).fill(0),cols=new Array(W).fill(0);
 for(let y=0;y<H;y++)for(let x=0;x<W;x++)if(act[y*W+x]>1.2){rows[y]++;cols[x]++}
 const mr=Math.max(...rows),mc=Math.max(...cols);
 if(mr>=3&&mc>=3){const r=rows.map(v=>v>=mr*.25),c=cols.map(v=>v>=mc*.25);
  const n=[c.indexOf(true),r.indexOf(true),W-c.slice().reverse().indexOf(true),H-r.slice().reverse().indexOf(true)];
  for(let i=0;i<4;i++){const grow=i<2?n[i]<box[i]:n[i]>box[i];box[i]+=(n[i]-box[i])*(grow?.5:.05)}}
 const x0=Math.floor(box[0]),y0=Math.floor(box[1]),x1=Math.ceil(box[2]),y1=Math.ceil(box[3]);
 // average, leaning toward brighter pixels so a fireball reads orange, not brown
 let R=0,G=0,B=0,n=0,L=0,cnt=0;
 for(let y=y0;y<y1;y++)for(let x=x0;x<x1;x++){const p=(y*W+x)*4,l=lum(d,p),w=1+l/40;R+=d[p]*w;G+=d[p+1]*w;B+=d[p+2]*w;n+=w;L+=l;cnt++}
 if(!cnt||L/cnt<6)return null;   // black picture (dark scene, or Netflix blocking it)
 return[R/n,G/n,B/n]}

// ---- sound: loudness and beats
let ac=null,an=null,freq=null,prevSpec=null,fluxHist=[],lastBeat=0,pulse=0,loud=0,loudMin=1,loudMax=0;
function listen(){
 if(!an)return;
 an.getByteFrequencyData(freq);const hz=ac.sampleRate/an.fftSize,lo=Math.max(1,Math.floor(30/hz)),hi=Math.ceil(220/hz);
 if(!prevSpec)prevSpec=new Uint8Array(freq.length);
 let flux=0,all=0;
 for(let k=lo;k<=hi;k++){const d=freq[k]-prevSpec[k];if(d>0)flux+=d}
 for(let k=1;k<freq.length/4;k++)all+=freq[k];
 prevSpec.set(freq);fluxHist.push(flux);if(fluxHist.length>45)fluxHist.shift();
 const m=fluxHist.reduce((a,b)=>a+b,0)/fluxHist.length,sd=Math.sqrt(fluxHist.reduce((a,b)=>a+(b-m)*(b-m),0)/fluxHist.length);
 const now=performance.now();
 if(flux>m+1.3*sd+3&&now-lastBeat>170){pulse=1;lastBeat=now}else pulse*=.82;
 const l=all/(freq.length/4*255);loud=loud*.9+l*.1;
 loudMin=Math.min(loudMin+.0008,loud);loudMax=Math.max(loudMax-.0008,loud)}

function hsv(h,s,v){const f=n=>{const k=(n+h*6)%6;return v*(1-s*Math.max(0,Math.min(k,4-k,1)))};return[f(5)*255,f(3)*255,f(1)*255]}
function toHsv(r,g,b){const mx=Math.max(r,g,b),mn=Math.min(r,g,b),d=mx-mn;let h=0;
 if(d>0){h=mx===r?((g-b)/d)%6:mx===g?(b-r)/d+2:(r-g)/d+4;h/=6;if(h<0)h+=1}return[h,mx?d/mx:0,mx/255]}

// ---- one frame for the strip
const cur=[0,0,0],frame=new Uint8Array(N*3),led=new Float32Array(N*3),CENTRE=N*.4;let hue=.08,lastFilm=[255,140,50],running=false,picture=false;
function tick(){
 if(!running)return;
 listen();
 const sound=an&&loudMax>.02,swell=loudMax-loudMin>.03?(loud-loudMin)/(loudMax-loudMin):.5;
 let target,k;
 if(opt.mode==="film"){
  const c=gotFrame?filmColour():null;picture=!!c;
  if(c){let[h,s,v]=toHsv(...c);s=Math.min(1,s*1.25);v=.25+.75*Math.pow(v,.6);lastFilm=hsv(h,s,1);target=hsv(h,s,v)}
  else target=lastFilm.map(x=>x*.6);                   // dark or blocked picture: keep a warm/last colour
  k=sound?.55+.45*swell+.35*pulse:1;                    // brighter when loud, a small flare on big hits
 }else{
  // music: one colour that drifts a little on each beat; the light spreads out
  // from the middle with the loudness and flares on every beat
  if(pulse>.99)hue=(hue+.04)%1;
  const c=hsv(hue,.9,1),lvl=sound?Math.max(pulse,.6*swell):.5,half=4+lvl*N*.6,flare=sound?.35+.65*Math.max(pulse,.3*swell):.6;
  for(let i=0;i<N;i++){const d=Math.abs(i-CENTRE),edge=d<half?1:Math.max(0,1-(d-half)/5),b=(.06+.94*edge)*flare*opt.lv;
   for(let j=0;j<3;j++){const t=c[j]*b;led[i*3+j]+=(t-led[i*3+j])*(t>led[i*3+j]?.7:.25);frame[i*3+j]=Math.round(led[i*3+j])}}  // fast up, softer down
  $("sw").style.background=`linear-gradient(90deg,#000,rgb(${c.map(x=>Math.round(x*flare)).join(",")}) 50%,#000)`;
  return send();
 }
 k=Math.min(1.15,k)*opt.lv;
 const ease=opt.mode==="film"?.12:.5;                  // film changes smoothly, music snaps to the beat
 for(let j=0;j<3;j++)cur[j]+=(Math.min(255,target[j]*k)-cur[j])*ease;
 for(let i=0;i<N;i++)for(let j=0;j<3;j++)frame[i*3+j]=led[i*3+j]=Math.round(cur[j]);
 $("sw").style.background=`rgb(${cur.map(Math.round).join(",")})`;
 send();
}
function send(){
 if(wsOk&&ws.bufferedAmount===0)ws.send(frame);
 $("st").textContent=!wsOk?"Connecting to the strip…":!an?"Synced, but no sound shared: next time switch on “Share audio”.":
  opt.mode==="film"&&!picture?"Synced ✓ · picture dark or blocked, following the sound":"Synced ✓";
}

// ---- capture
let stream=null,reader=null,video=null;
async function readFrames(track){
 reader=new MediaStreamTrackProcessor({track}).readable.getReader();
 while(running){const{value:f,done}=await reader.read();if(done||!f)break;
  try{const bm=await createImageBitmap(f,{resizeWidth:W,resizeHeight:H,resizeQuality:"low"});cx.drawImage(bm,0,0);bm.close();gotFrame=true}
  catch(e){}finally{f.close()}}}
// A worker timer keeps this running while the window is behind the film.
const worker=new Worker(URL.createObjectURL(new Blob(["setInterval(()=>postMessage(0),33)"],{type:"text/javascript"})));
worker.onmessage=()=>{if(video&&video.videoWidth){cx.drawImage(video,0,0,W,H);gotFrame=true}tick()};

async function start(){
 try{stream=await navigator.mediaDevices.getDisplayMedia({video:{frameRate:30,width:640},audio:{echoCancellation:false,noiseSuppression:false,autoGainControl:false},systemAudio:"include",selfBrowserSurface:"exclude"})}
 catch(e){$("st").textContent="Sharing was cancelled.";return}
 running=true;$("go").textContent="Stop";$("go").classList.add("stop");
 const vt=stream.getVideoTracks()[0];
 vt.onended=stop;
 if(opt.mode==="music")vt.enabled=false;   // music only needs the sound
 const useVideo=()=>{if(reader){reader.cancel().catch(()=>{});reader=null}
  video=document.createElement("video");video.muted=true;video.srcObject=new MediaStream([vt]);video.play().catch(()=>{})};
 if(window.MediaStreamTrackProcessor){readFrames(vt.clone()).catch(useVideo);setTimeout(()=>{if(running&&!gotFrame)useVideo()},1500)}
 else useVideo();
 if(stream.getAudioTracks().length){ac=new AudioContext();const src=ac.createMediaStreamSource(new MediaStream(stream.getAudioTracks()));
  an=ac.createAnalyser();an.fftSize=2048;an.smoothingTimeConstant=.2;src.connect(an);freq=new Uint8Array(an.frequencyBinCount)}
 connect()}
function stop(){running=false;seen=false;gotFrame=false;act.fill(0);box.splice(0,4,0,0,W,H);
 if(reader){reader.cancel().catch(()=>{});reader=null}
 if(stream)stream.getTracks().forEach(t=>t.stop());if(ac)ac.close();an=null;ac=null;video=null;stream=null;prevSpec=null;fluxHist=[];loudMin=1;loudMax=0;
 if(ws){ws.onclose=null;ws.close()}wsOk=false;$("go").textContent="Start";$("go").classList.remove("stop");
 $("st").textContent="Stopped. The strip goes back to its normal mode.";$("sw").style.background="#000"}
$("go").onclick=()=>running?stop():start();
</script></body></html>)HTML";
