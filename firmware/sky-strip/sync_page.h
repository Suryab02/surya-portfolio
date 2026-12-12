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
<label for="lv">Brightness</label><input id="lv" type="range" min="10" max="100" value="100">
<label>Where the strip starts (seen from your chair)</label>
<div class="seg" id="side"><button data-v="right">Top right</button><button data-v="left">Top left</button></div>
<label for="top">LEDs across the top (the rest go down the side)</label><input id="top" type="range" min="20" max="60" value="48">
<p class="small">When Chrome asks what to share: pick <b>Entire screen</b> and switch on <b>Also share system audio</b> (for Spotify, VLC, any app), or pick a <b>Chrome tab</b> with <b>Also share tab audio</b> (YouTube, Spotify web). Keep this page in its own small window, not a background tab, so it keeps running. Netflix, Prime and Hotstar block screen recording: there the lights follow the sound only.</p>
</main><script>
const N=60,$=id=>document.getElementById(id);
const opt={mix:"both",side:"right",top:48,bass:.7,lv:1};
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
let stream=null,running=false,video=null,ac=null,an=null,freq=null,reader=null,lastFrameAt=0;
const W=64,H=36,cv=document.createElement("canvas");cv.width=W;cv.height=H;const cx=cv.getContext("2d",{willReadFrequently:true});
const frame=new Uint8Array(N*3),fresh=new Float32Array(N*3),act=new Float32Array(W*H),prevL=new Float32Array(W*H),box=[0,0,W,H];let seen=false;
let pulse=0,hueT=0,lastHue=0,prevSpec=null,fluxHist=[],lastBeat=0,lvl=0,lvlMin=1,lvlMax=0,startedAt=0;

const lumOf=(d,p)=>d[p]*.3+d[p+1]*.59+d[p+2]*.11;
function rgb2hsv(r,g,b){const mx=Math.max(r,g,b),mn=Math.min(r,g,b),d=mx-mn;let h=0;
 if(d>0){h=mx===r?((g-b)/d)%6:mx===g?(b-r)/d+2:(r-g)/d+4;h/=6;if(h<0)h+=1}return[h,mx?d/mx:0,mx/255]}
function hsv2rgb(h,s,v){const f=n=>{const k=(n+h*6)%6;return v*(1-s*Math.max(0,Math.min(k,4-k,1)))};return[f(5)*255,f(3)*255,f(1)*255]}

// Average colour of a box, leaning toward its brighter pixels so a fireball on a
// dark sky reads as orange, not brown.
function boxColour(d,x0,y0,x1,y1){let r=0,g=0,b=0,n=0;
 for(let y=y0;y<y1;y++)for(let x=x0;x<x1;x++){const p=(y*W+x)*4,w=1+lumOf(d,p)/40;r+=d[p]*w;g+=d[p+1]*w;b+=d[p+2]*w;n+=w}
 return n?[r/n,g/n,b/n]:[0,0,0]}

// Work out the colour every LED should show from the current picture.
function screenColours(d){
 // skip black bars above/below (and beside) the film
 // and any page around a video that isn't full screen: the film is the part of
 // the picture that keeps changing, so track per-pixel motion and use its box
 let y0=0,y1=H,x0=0,x1=W;
 const first=!seen;seen=true;
 for(let k=0;k<W*H;k++){const l=lumOf(d,k*4);if(!first)act[k]=act[k]*.94+Math.abs(l-prevL[k])*.06;prevL[k]=l}
 const rows=new Array(H).fill(0),cols=new Array(W).fill(0);
 for(let y=0;y<H;y++)for(let x=0;x<W;x++)if(act[y*W+x]>1.2){rows[y]++;cols[x]++}
 const mr=Math.max(...rows),mc=Math.max(...cols);
 if(mr>=3&&mc>=3){const ry=rows.map(v=>v>=mr*.25),cx2=cols.map(v=>v>=mc*.25);
  const b0=ry.indexOf(true),b1=H-ry.slice().reverse().indexOf(true),c0=cx2.indexOf(true),c1=W-cx2.slice().reverse().indexOf(true);
  // move the remembered box toward the moving area (quick to grow, slow to shrink)
  const mv=(o,n,grow)=>o+(n-o)*(grow?.5:.05);
  box[0]=mv(box[0],c0,c0<box[0]);box[1]=mv(box[1],b0,b0<box[1]);box[2]=mv(box[2],c1,c1>box[2]);box[3]=mv(box[3],b1,b1>box[3])}
 x0=Math.max(0,Math.floor(box[0]));y0=Math.max(0,Math.floor(box[1]));x1=Math.min(W,Math.ceil(box[2]));y1=Math.min(H,Math.ceil(box[3]));
 // then skip black bars inside that box
 const rowL=y=>{let s=0;for(let x=x0;x<x1;x++)s+=lumOf(d,(y*W+x)*4);return s/(x1-x0)};
 const colL=x=>{let s=0;for(let y=y0;y<y1;y++)s+=lumOf(d,(y*W+x)*4);return s/(y1-y0)};
 while(y0<y1-3&&rowL(y0)<14)y0++;while(y1>y0+3&&rowL(y1-1)<14)y1--;
 while(x0<x1-3&&colL(x0)<14)x0++;while(x1>x0+3&&colL(x1-1)<14)x1--;
 if(y1-y0<3||x1-x0<3)return null;   // the whole picture is black
 const all=boxColour(d,x0,y0,x1,y1),top=Math.round(opt.top),cw=x1-x0,ch=y1-y0;
 const depth=Math.max(4,Math.round(ch*.45)),half=Math.max(2,Math.round(cw/top));
 const sd=Math.max(4,Math.round(cw*.2));
 for(let i=0;i<N;i++){let c;
  if(i<top){let u=top>1?i/(top-1):0;if(opt.side==="right")u=1-u;const mx=Math.round(x0+u*(cw-1));
   c=boxColour(d,Math.max(x0,mx-half),y0,Math.min(x1,mx+half+1),Math.min(y1,y0+depth))}
  else{const side=N-top,v=side>1?(i-top)/(side-1):0,my=Math.round(y0+v*(ch-1)),hy=Math.max(2,Math.round(ch/side));
   const a=opt.side==="right"?x0:x1-sd;c=boxColour(d,a,Math.max(y0,my-hy),a+sd,Math.min(y1,my+hy+1))}
  for(let j=0;j<3;j++)fresh[i*3+j]=c[j]*.65+all[j]*.35}
 return true}

function tick(){
 if(!running)return;
 // music: detect beats as sudden rises in the bass (spectral flux) compared
 // with the last ~1.5 s, so it works for quiet songs and loud trailers alike
 if(an){an.getByteFrequencyData(freq);const hz=ac.sampleRate/an.fftSize,lo=Math.max(1,Math.floor(30/hz)),hi=Math.ceil(220/hz);
  if(!prevSpec)prevSpec=new Uint8Array(freq.length);
  let flux=0,e=0;for(let k=lo;k<=hi;k++){const d=freq[k]-prevSpec[k];if(d>0)flux+=d;e+=freq[k]}
  prevSpec.set(freq);
  fluxHist.push(flux);if(fluxHist.length>45)fluxHist.shift();
  const m=fluxHist.reduce((a,b)=>a+b,0)/fluxHist.length,sd=Math.sqrt(fluxHist.reduce((a,b)=>a+(b-m)*(b-m),0)/fluxHist.length);
  const now=performance.now();
  if(flux>m+1.3*sd+3&&now-lastBeat>170){pulse=1;lastBeat=now;hueT+=.07}else pulse*=.8;
  // overall bass loudness, scaled to its recent range: the strip also swells with it
  lvl=lvl*.7+(e/((hi-lo+1)*255))*.3;lvlMin=Math.min(lvlMin+.0015,lvl);lvlMax=Math.max(lvlMax-.0015,lvl)}
 const useScreen=opt.mix!=="music",useMusic=opt.mix!=="screen"&&an;
 let ok=null;
 if(useScreen&&video&&video.videoWidth>0&&!reader)cx.drawImage(video,0,0,W,H);
 if(useScreen&&(reader?lastFrameAt:video&&video.videoWidth>0))ok=screenColours(cx.getImageData(0,0,W,H).data);
 hueT+=.002;
 const swell=lvlMax-lvlMin>.04?(lvl-lvlMin)/(lvlMax-lvlMin):0;
 const beatK=useMusic?Math.max(pulse,.3*swell):0,depth=.9*opt.bass*Math.min(1,lvlMax*8);  // no dimming in silence   // how far the light dips between beats
 for(let i=0;i<N;i++){let h,s,v;
  if(ok){[h,s,v]=rgb2hsv(fresh[i*3],fresh[i*3+1],fresh[i*3+2]);
   if(v>.04&&s>.08)lastHue=h;
   s=Math.min(1,s*1.4);                         // a wall needs more vivid colour than a screen
   v=.12+.88*Math.pow(v,.55)}                   // lift dark scenes so they still glow
  else if(opt.mix==="music"&&an){h=(hueT+i/N*.5)%1;s=1;v=1}  // music only: colours that move on every beat
  else{h=lastHue;s=.85;v=ok===null&&useMusic?.55:.08}          // dark picture: keep the last scene colour
  if(useMusic)v*=1-depth+depth*beatK;                          // dim between beats, full on the beat
  const c=hsv2rgb(h,s,Math.min(1,v*opt.lv));
  for(let j=0;j<3;j++)frame[i*3+j]=Math.round(frame[i*3+j]*.2+c[j]*.8)}
 for(let i=0;i<N;i++)cells[opt.side==="right"?N-1-i:i].style.background=`rgb(${frame[i*3]},${frame[i*3+1]},${frame[i*3+2]})`;
 if(wsOk&&ws.bufferedAmount===0)ws.send(frame);
 const pic=!useScreen?"screen off":ok?"screen ✓":(reader?lastFrameAt:video&&video.videoWidth)?"screen dark":"no picture yet";
 $("st").textContent=(wsOk?"Connected to strip":"Connecting to strip…")+" · "+pic+" · "+(an?(pulse>.6?"sound ✓ ●":"sound ✓"):"no sound: tick “Also share audio”");
}

// Frames: read every captured frame directly when the browser allows it
// (keeps working while this window is hidden behind the film), otherwise
// sample a <video> element on a timer.
async function readFrames(track){
 reader=new MediaStreamTrackProcessor({track}).readable.getReader();
 while(running){const{value:f,done}=await reader.read();if(done||!f)break;
  try{const bm=await createImageBitmap(f,{resizeWidth:W,resizeHeight:H,resizeQuality:"low"});cx.drawImage(bm,0,0);bm.close();lastFrameAt=performance.now();tick()}
  catch(e){}finally{f.close()}}}
// A worker keeps a backup timer running when this window isn't focused.
const worker=new Worker(URL.createObjectURL(new Blob(["setInterval(()=>postMessage(0),33)"],{type:"text/javascript"})));
worker.onmessage=()=>{if(!reader||performance.now()-lastFrameAt>120)tick()};

async function start(){
 try{stream=await navigator.mediaDevices.getDisplayMedia({video:{frameRate:30,width:640},audio:{echoCancellation:false,noiseSuppression:false,autoGainControl:false},systemAudio:"include",selfBrowserSurface:"exclude"})}
 catch(e){$("st").textContent="Sharing was cancelled.";return}
 running=true;$("go").textContent="Stop sync";$("go").classList.add("stop");
 const vt=stream.getVideoTracks()[0];
 const useVideo=()=>{if(reader){reader.cancel().catch(()=>{});reader=null}
  video=document.createElement("video");video.muted=true;video.srcObject=new MediaStream([vt]);video.play().catch(()=>{})};
 startedAt=performance.now();
 if(window.MediaStreamTrackProcessor){readFrames(vt.clone()).catch(useVideo);
  setTimeout(()=>{if(running&&!lastFrameAt)useVideo()},1500)}   // no frames this way: fall back
 else useVideo();
 if(stream.getAudioTracks().length){ac=new AudioContext();const src=ac.createMediaStreamSource(new MediaStream(stream.getAudioTracks()));
  an=ac.createAnalyser();an.fftSize=2048;an.smoothingTimeConstant=.2;src.connect(an);freq=new Uint8Array(an.frequencyBinCount)}
 vt.onended=stop;connect()}
function stop(){running=false;seen=false;act.fill(0);box.splice(0,4,0,0,W,H);if(reader){reader.cancel().catch(()=>{});reader=null}lastFrameAt=0;
 if(stream)stream.getTracks().forEach(t=>t.stop());if(ac)ac.close();an=null;ac=null;video=null;stream=null;
 if(ws){ws.onclose=null;ws.close()}wsOk=false;$("go").textContent="Start sync";$("go").classList.remove("stop");$("st").textContent="Stopped. The strip goes back to its normal mode.";
 cells.forEach(c=>c.style.background="")}
$("go").onclick=()=>running?stop():start();
</script></body></html>)HTML";
