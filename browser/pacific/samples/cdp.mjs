// SPDX-License-Identifier: BSD-3-Clause
// Usage and boundaries in AUTOMATION.md. Disposable RAM sessions only.
import fs from 'node:fs';
import {pages as corrections,intercept,menu} from './fixes.mjs';
import {setTimeout as wait} from 'node:timers/promises';
import {execFileSync} from 'node:child_process';
import {configurePage,endSession,finished,inspect,sampleRoot,snapshot,spec} from './controls.mjs';

const adb=(...args)=>execFileSync('adb',['-s','PACIFICRAM',...args],{encoding:'utf8',timeout:4500}).trim();
const out=(...r)=>console.log(new Date().toISOString().slice(11,23),...r);
const allowed=new Set(fs.readFileSync(new URL('./pages.txt',import.meta.url),'utf8').trim().split('\n').concat('probe.html'));
let observer=fs.readFileSync(new URL('./observe.js',import.meta.url),'utf8');
const input=process.argv.slice(2);
if(!input.length || input.some(x=>!allowed.has(x)))throw Error('Supply one or more paths from pages.txt or probe.html');
const destroyControl=process.env.PACIFIC_DESTROY_CONTROL==='1';
if(destroyControl&&(input.length!==1||input[0]!=='layers-samples/destroy-layer.html'))
  throw Error('Destroy control must run in isolation on destroy-layer.html');
const plan=input.map(page=>spec(page,process.env.VARIANT||'default'));
const projection=process.env.COMPAT==='projection';
if(process.env.COMPAT&&!projection)throw Error('Unknown compatibility experiment');
const probeMV=process.env.PACIFIC_MULTIVIEW_PROBE==='1';
const fork=process.env.PACIFIC_FORK==='1';
const packed=process.env.PACIFIC_PACKED||(fork?'scene':undefined);
if(fork&&!['scene','benchmark'].includes(packed))throw Error('Unsupported fork mode');
let reader;
const corrected=process.env.PACIFIC_SOURCE_CONTROL==='1';
const nativeReadback=process.env.PACIFIC_NATIVE_READBACK==='1';
if(nativeReadback){
  if(!corrected||input.length!==1||input[0]!=='layers-samples/proj-multiview.html')
    throw Error('Use native readback with the projection gate correction alone');
  observer+='\n'+fs.readFileSync(new URL('./packed-observer.js',import.meta.url),'utf8');
}
if((packed||probeMV)&&(input.length!==1||corrected||process.env.VARIANT||projection||
    destroyControl||process.env.PACIFIC_MENU_CONTROL||process.env.PACIFIC_VIDEO_STATS))
  throw Error('Run multiview diagnostics separately');
if(probeMV&&(packed||input[0]!=='probe.html'))throw Error('Use probe.html alone to inspect multiview');
const lod=packed==='lod-scene'||packed==='lod-benchmark';
const lodScale=process.env.PACIFIC_SCALE,lodEncoder=process.env.PACIFIC_ENCODER;
const mesh=process.env.PACIFIC_MESH,requestedQueue=process.env.PACIFIC_QUEUE;
// Configure and verify the base two-slot page before changing only its cap.
let queue=requestedQueue==='three'?'two':requestedQueue;
if((mesh||queue)&&!lod)throw Error('Select lod-scene or lod-benchmark for mesh and queue controls');
let catalog,assets,lodRun;
const proofByScript={};
const gpuPass=process.env.PACIFIC_GPU_PASS;
const sustained=process.env.PACIFIC_SUSTAIN;
const grid=process.env.PACIFIC_GRID,alu=process.env.PACIFIC_ALU;
const tune=grid!==undefined||alu!==undefined;
const capture=process.env.PACIFIC_CAPTURE;
const room=process.env.PACIFIC_ROOM;
const aa=process.env.PACIFIC_AA;
const balanced=process.env.PACIFIC_GEOMETRY;
const queueTiming=process.env.PACIFIC_QUEUE_TIMING;
if(queueTiming!==undefined&&(queueTiming!=='1'||packed!=='lod-benchmark'||gpuPass!=='combined'||capture||sustained))
  throw Error('Use PACIFIC_QUEUE_TIMING=1 on a 10 s combined benchmark without capture');
const meter=process.env.PACIFIC_OBSERVER;
const cpu=process.env.PACIFIC_CPU;
const depth=process.env.PACIFIC_DEPTH;
if(depth!==undefined&&(depth!=='local'||packed!=='lod-benchmark'||!grid||
    !['combined','profile-queue'].includes(gpuPass)))
  throw Error('Use PACIFIC_DEPTH=local with a grid and combined pass');
const localDepth=depth?await import('./local-depth.mjs'):null;
if(cpu!==undefined&&(cpu!=='draws'||room!=='lean'))
  throw Error('Use PACIFIC_CPU=draws with PACIFIC_ROOM=lean');
if(meter!==undefined&&(meter!=='compact'||packed!=='lod-benchmark'||!['combined','profile-queue'].includes(gpuPass)||capture))
  throw Error('Use PACIFIC_OBSERVER=compact on a combined benchmark without capture');
const lowAlloc=meter?await import('./compact-observer.mjs'):null;
if(balanced!==undefined&&(balanced!=='balanced'||!grid||!['combined','profile-combined','profile-combined-resolve','profile-queue'].includes(gpuPass)))
  throw Error('PACIFIC_GEOMETRY=balanced requires combined plus a grid');
if(aa!==undefined&&(aa==='1'&&!['combined','profile-queue'].includes(gpuPass)||!['1','4'].includes(aa)||!tune||!['combined','profile-combined','profile-combined-resolve','profile-queue'].includes(gpuPass)))
  throw Error('PACIFIC_AA=1 or 4 requires a grid and combined pass');
if(room!==undefined&&(!['analytic','lean'].includes(room)||room==='lean'&&!tune||!['combined','profile-combined','profile-combined-resolve','profile-queue'].includes(gpuPass)))
  throw Error('Use PACIFIC_ROOM=analytic or lean with combined or profile-combined');
if(capture!==undefined&&(!capture||!tune||sustained||gpuPass!=='combined'))
  throw Error('Use isolated PACIFIC_GRID and combined without timing for capture');
const prime=process.env.PACIFIC_XR_PRIME;
if(prime!==undefined){
  if(prime!=='2'||packed!=='lod-benchmark'||input.length!==1||
     input[0]!=='webgpu/input-selection-benchmark.html')
    throw Error('Use PACIFIC_XR_PRIME=2 on the isolated WebGPU lod-benchmark');
  observer=fs.readFileSync(new URL('./xr-prime.js',import.meta.url),'utf8')+'\n'+observer;
}
if(sustained&&sustained!=='60')throw Error('The sustained control is fixed at 60 seconds');
if((gpuPass||sustained||tune)&&(packed!=='lod-benchmark'||mesh!=='original'||
    queue!=='two'||lodScale!=='1'||lodEncoder!=='bundle'))
  throw Error('Pass profiling requires the full native two-slot bundle workload');
if(lod){
  const {setup}=await import('./lod.mjs');
  lodRun=setup(plan[0],packed,spec('vr-barebones.html').selector,lodScale,lodEncoder,mesh,queue);
  ({catalog,assets}=lodRun);
  if(gpuPass)(await import('./gpu-workload.mjs')).configureGPU(lodRun,gpuPass);
  if(sustained)(await import('./gpu-sustain.mjs')).configureMinute(lodRun,gpuPass);
  if(tune)(await import('./quality.mjs')).configureQuality(lodRun,grid,alu,gpuPass,balanced);
  if(aa==='1'){
    plan[0].variant='no-msaa';
    lodRun.aa=1;
    lodRun.variant+='-aa1';
  }
  if(capture)(await import('./quality-capture.mjs')).configureCapture(lodRun,capture);
  if(room)(await import('./room.mjs')).configureRoom(lodRun,room);
  if(cpu)(await import('./reuse-draws.mjs')).configureDrawReuse(lodRun);
  if(balanced)(await import('./cull.mjs')).configureCull(lodRun);
  if(localDepth)localDepth.configureLocalDepth(lodRun);
  if(gpuPass==='no-msaa'||gpuPass==='no-ripple')plan[0].variant=gpuPass;
  if(requestedQueue==='three'){
    (await import('./gpu-three.mjs')).configureThird(lodRun,gpuPass);
    queue=requestedQueue;
  }
  observer+='\n'+lodRun.observer;
  if(lowAlloc)observer=lowAlloc.scope(observer);
  if(queueTiming)observer=(await import('./queue-timing.mjs')).install(observer);
}else if(packed){
  const {setup}=await import('./packed.mjs');
  ({catalog,assets}=setup(plan[0],packed,spec('vr-barebones.html').selector));
  observer+='\n'+fs.readFileSync(new URL('./packed-observer.js',import.meta.url),'utf8');
}
const prism=process.env.PACIFIC_PRISM?await import('./prism.mjs'):null;
const prismOptions=prism?.options(process.env);
if(prism&&(packed||probeMV||corrected||projection||input.length!==1||input[0]!==prism.path))
  throw Error('Run Prism alone on the pinned WebGPU barebones page');
const sourceControl=!!prism||corrected||(!fork&&!!packed);
const menuControl=process.env.PACIFIC_MENU_CONTROL==='1';
if(menuControl&&(!sourceControl||input.length!==1||input[0]!=='layers-samples/eqrt-video.html'))
  throw Error('Menu control requires the corrected video page alone');
let proof,menuProof,failed;
if(sourceControl){
  if(!packed&&!prism&&(projection||destroyControl||process.env.VARIANT||input.some(page=>!corrections.has(page)||page===menu)))
    throw Error('Corrected source controls must run separately');
  out('CONTROL ONLY: corrected source excluded from the native matrix');
}
const codecProbeEnabled=process.env.PACIFIC_CODEC_PROBE==='1';
if(codecProbeEnabled&&plan.some(c=>c.variant!=='everest-vp9'))
  throw Error('Codec probe requires the explicit Everest transcode control');
const original=process.env.PACIFIC_ORIGINAL==='1';
const compact=process.env.PACIFIC_COMPACT==='1';
const focus=original&&compact&&process.env.PACIFIC_NO_FOCUS!=='1';
if(original){
  if(plan.length!==1||plan[0].variant!=='default'||packed||projection||sourceControl)
    throw Error('Choose a single original video page');
  const movie=process.env.PACIFIC_MOVIE||'default';
  if(!['default','mono','sloths'].includes(movie)||
     (movie!=='default'&&plan[0].page!=='webgpu/media-layer-sample.html'))
    throw Error('Choose a supported video layout');
  const settings={movie,compact,focus,nativePCM:process.env.PACIFIC_NATIVE_PCM==='1'};
  const bridge=fs.readFileSync(new URL('./original-frames.js',import.meta.url),'utf8');
  observer+='\n('+bridge+'\n)('+JSON.stringify(settings)+');';
}
const videoStats=original||process.env.PACIFIC_VIDEO_STATS==='1'||plan.some(c=>c.variant==='everest-vp9');
if(videoStats){
  if(plan.some(c=>!c.media&&c.page!=='layers-samples/eqrt-video.html'))
    throw Error('Use video evidence only for video pages');
  for(const config of plan){
    config.videoStats=true;
    if(original)config.original=true;
  }
  observer+='\n'+fs.readFileSync(new URL('./video-observer.js',import.meta.url),'utf8');
}
if(projection&&destroyControl)throw Error('Choose one compatibility control');
if(projection){
  if(plan.some(config=>!config.redraw))throw Error('Only the four WebGPU geometric pages are supported');
  for(const config of plan)config.projection=true;
  observer+='\n'+fs.readFileSync(new URL('./compose.js',import.meta.url),'utf8');
  out('compatibility experiment','one projection, no native geometric layers');
}
if(typeof WebSocket!=='function')throw Error('Use Node.js 22.4 or newer');
if(adb('shell','uname -r')!=='4.4.302-pacific')throw Error('No Pacific RAM lab');
const uptime=Number(adb('shell','cat /proc/uptime').split(' ')[0]);
if(!Number.isFinite(uptime) || uptime<=0 || uptime>=298)throw Error('Outside RAM run window');
if(sustained&&uptime>195)throw Error('Insufficient time left in RAM trial');
const deadline=performance.now()+(298-uptime)*1000;
const port=adb('forward','tcp:0','localabstract:chrome_devtools_remote');
let controlID;
let ws,seq=0,root,pg,granted=false,polyfill=false,crashed=false;
const settleXR=process.env.PACIFIC_XR_SETTLE==='1';
const pending=new Map();
function call(method,params={},limit=4800) {
  const id=++seq;
  return new Promise((resolve,reject)=>{
    const t=setTimeout(()=>{pending.delete(id);reject(Error('timeout '+method))},limit);
    pending.set(id,msg=>{
      clearTimeout(t);pending.delete(id);
      if(msg.error)reject(Error(method+': '+msg.error.message));
      else resolve(msg.result);
    });
    ws.send(JSON.stringify({id,method,params}));
  });
}
function budget(){
  if(crashed)throw Error('Tab crashed');
  if(performance.now()>=deadline)throw Error('RAM deadline');
}
function remaining(until){
  budget();
  const ms=until-performance.now();
  if(ms<=0)throw Error('XR teardown deadline');
  return Math.ceil(ms);
}
function transitionLimit(){
  return settleXR?Math.min(12000,remaining(deadline)):undefined;
}
async function evaluate(expression,userGesture=false,limit){
  const response=await call('Runtime.evaluate',{expression,returnByValue:true,awaitPromise:true,userGesture},
    limit??(packed&&pg==='tests/sponza.html'?Math.min(40000,Math.max(1,deadline-performance.now())):
        (gpuPass||sustained)&&settleXR?transitionLimit():undefined));
  if(response.exceptionDetails)throw Error(response.exceptionDetails.exception?.description || response.exceptionDetails.text);
  return response.result.value;
}
// One end() request only. Never replay an input or navigate on a timeout.
// On a busy guest the browser and XrHostActivity resume asynchronously.
async function awaitExit(url){
  const start=performance.now(),until=Math.min(deadline,start+18000);
  await evaluate(serialized(endSession),false,remaining(until));
  const ended=Math.round(performance.now()-start);
  let focused=false;
  for(;;){
    const state=await evaluate(`({
      url:location.href.split('#')[0],
      ended:!window.__xrSession && window.__xrprobe?.sessions?.findLast(
          s=>s.mode==='immersive-vr')?.status==='ended',
      visible:document.visibilityState==='visible'
    })`,false,remaining(until));
    if(state?.url!==url)throw Error('Unexpected sample URL during XR teardown');
    if(state.ended&&state.visible)break;
    if(state.ended&&!focused){
      await call('Page.bringToFront',{},remaining(until));
      focused=true;
    }
    await wait(Math.min(150,remaining(until)));
  }
  out('xr-exit',pg,JSON.stringify({endMs:ended,visibleMs:Math.round(performance.now()-start)}));
}
async function checkSite(href){
  const url=await evaluate('location.href');
  const u=new URL(url);
  if(sampleRoot({url,type:'page'},allowed,fork)?.href!==root.href ||
     (href&&u.origin+u.pathname+u.search!==href))throw Error('Unexpected sample URL');
}
async function connect(){
  let tab,lastError;
  for(let i=0;i<60&&!tab;i++){
    budget();
    let list;
    try{
      list=await (await fetch('http://127.0.0.1:'+port+'/json/list',
        {signal:AbortSignal.timeout(1400),redirect:'error'})).json();
    }catch(e){lastError=e.message;}
    const candidates=Array.isArray(list)?list.filter(x=>sampleRoot(x,allowed,fork)):[];
    // A browser restart can restore a second tab for a stale fixture.
    // A supplied root only narrows the set of already validated tabs.
    const hint=process.env.CURRENT_SAMPLE_ROOT;
    const matches=hint?candidates.filter(tab=>sampleRoot(tab,allowed,fork).href===hint):candidates;
    if(matches.length>1)throw Error('More than one matching sample tab');
    tab=matches[0];
    if(!tab)await wait(500);
  }
  if(!tab)throw Error('No sample tab in DevTools '+(lastError||''));
  root=sampleRoot(tab,allowed,fork);
  const w=new URL(tab.webSocketDebuggerUrl);
  if(w.protocol!=='ws:'||!['localhost','127.0.0.1'].includes(w.hostname)||
     !w.pathname.startsWith('/devtools/page/'))throw Error('Invalid endpoint');
  ws=new WebSocket('ws://127.0.0.1:'+port+w.pathname);
  ws.onmessage=({data})=>{
    const m=JSON.parse(data);
    if(pending.has(m.id)){pending.get(m.id)(m);return;}
    if(codecProbeEnabled&&m.method==='Media.playerPropertiesChanged'){
      const p=m.params.properties.filter(x=>/DecoderName|PlatformVideo|PlatformAudio|VideoResolution/.test(x.name));
      if(p.length)out('decoder',JSON.stringify(p));
    }
    reader?.event(m.method,m.params);
    if(sourceControl&&m.method==='Fetch.requestPaused'){
      const asset=m.params.request.url.slice(root.href.length);
      const change=prism?prism.replace(call,m.params,root.href,prismOptions):
        intercept(call,m.params,asset,root.href,catalog);
      change.then(result=>{
        if(packed&&asset!==pg)proofByScript[asset]=result;
        else if(asset===menu)menuProof=result;
        else proof=result;
        out('corrected-source',asset,JSON.stringify(result));
      }).catch(e=>{
        failed=e;
        out('correction-rejected',pg,e.message);
        call('Fetch.failRequest',{requestId:m.params.requestId,errorReason:'Aborted'}).catch(()=>{});
      });
      return;
    }
    if(m.method==='Runtime.consoleAPICalled'){
      const args=m.params.args.map(a=>a.value||a.description||'').join(' ');
      if(gpuPass&&args.startsWith('XRWEB GPU '))out('gpu-pass',args.slice(10,1034));
      if(/Injected Layers Polyfill/.test(args))polyfill=true;
      if(/Injected Layers Polyfill|multiview2? extension is/.test(args)||/error|warning/.test(m.params.type)||
         /XRWEB (session|draw|fatal|xr:packed)/.test(args))out('console',args.slice(0,240));
    }
    if(m.method==='Runtime.exceptionThrown')out('exception',m.params.exceptionDetails.exception?.description?.slice(0,220));
    if(m.method==='Inspector.targetCrashed'){crashed=true;out('crash');}
  };
  await new Promise((resolve,reject)=>{
    const timer=setTimeout(()=>reject(Error('DevTools connection timeout')),5000);
    ws.onopen=()=>{clearTimeout(timer);resolve();};
    ws.onerror=()=>{clearTimeout(timer);reject(Error('Cannot attach'));};
  });
  await call('Page.enable');await call('Runtime.enable');
  await checkSite();
  if(fork){
    const {observeFork}=await import('./fork.mjs');
    reader=observeFork(root.href,assets,call);
    await call('Network.enable',{maxTotalBufferSize:6*1024*1024,maxResourceBufferSize:512*1024});
    await call('Network.setCacheDisabled',{cacheDisabled:true});
  }
  if(sourceControl){
    await call('Network.enable');
    await call('Network.setCacheDisabled',{cacheDisabled:true});
    const paths=assets||[...new Set(menuControl?[...input,menu]:input)];
    await call('Fetch.enable',{patterns:paths.map(page=>({
      urlPattern:root.href+page,resourceType:page.endsWith('.js')?'Script':'Document',requestStage:'Response'}))});
  }
  // Guard the instrumentation in case of a navigation away from this tab.
  await call('Page.addScriptToEvaluateOnNewDocument',{
    source:'if(location.origin==='+JSON.stringify(root.origin)+'&&location.pathname.startsWith('+
      JSON.stringify(root.pathname)+')){'+observer+'\n}'});
  if(destroyControl){
    const script=fs.readFileSync(new URL('./destroy-control.js',import.meta.url),'utf8');
    const url=new URL(input[0],root).href;
    const installed=await call('Page.addScriptToEvaluateOnNewDocument',{
      source:'if(location.href==='+JSON.stringify(url)+'){'+script+'\n}'});
    controlID=installed.identifier;
    if(!controlID)throw Error('No destroy control identifier');
    out('CONTROL ONLY: results excluded from the native matrix');
  }
  if(probeMV)return;
  // A timeout may mean the grant took effect but we never received the reply.
  granted=true;
  await call('Browser.grantPermissions',{permissions:['vr'],origin:root.origin});
  out('vr granted for loopback');
}
async function ensureVisible(){
  if(await evaluate('document.visibilityState==="visible"'))return;
  await call('Page.bringToFront');await wait(150);
  if(await evaluate('document.visibilityState==="visible"'))return;
  adb('shell','touch /data/local/tmp/apptest/return-web');
  for(let i=0;i<12;i++){
    await wait(170);
    if(await evaluate('document.visibilityState==="visible"'))return;
    if(i===4)await call('Page.bringToFront');
  }
  throw Error('Tab still hidden after Android focus recovery');
}
function serialized(fn,...args){
  return '('+fn.toString()+')('+args.map(arg=>JSON.stringify(arg)).join(',')+')';
}
async function run(config){
  const {page,variant}=config;
  budget();pg=page;proof=null;menuProof=null;failed=null;
  out('start',page);
  await checkSite();
  await ensureVisible();
  const url=new URL(page+(fork?'?packed=1':''),root).href;
  if((original||prism||page==='webgpu/input-selection-benchmark.html'||(fork&&page==='tests/sponza.html')) &&
     (await evaluate('location.href')).split('#')[0]===url){
    // Same-URL reloads on the Android host can retain disabled benchmark
    // controls. Leave the document first. Do not force-enable any input.
    const reset=new URL('vr-barebones.html',root).href;
    const nav=await call('Page.navigate',{url:reset},transitionLimit());
    if(nav.errorText)throw Error(nav.errorText);
    await wait(700);
    await checkSite(reset);
    out('left previous sample document');
  }
  // A fresh document lets the observer see inline sessions and early JS errors.
  polyfill=false;
  const r=await call('Page.navigate',{url},transitionLimit());
  if(r.errorText)throw Error(r.errorText);
  await wait(340);
  if(failed)throw failed;
  if(sourceControl&&!proof)throw Error('Missing correction proof');
  let state,activated='none',configured=['default','tracking'].includes(variant);
  if(fork&&page==='layers-samples/input-selection-spacewarp.html'){
    config.variant='no-spacewarp';
    config.fork=true;
    configured=false;
  }
  const info=serialized(inspect,config,url);
  for(let i=0;i<65;i++){
    budget();
    try{
      state=await evaluate(info,false,packed&&page==='tests/sponza.html'?undefined:transitionLimit());
      if(state?.hidden){await checkSite(url);await ensureVisible();continue;}
      if(state&&!configured){
        // The legacy sample sets disabled=readyState>2 when its asynchronous
        // XR support check resolves. Let that check settle before selecting
        // the transcode so the page's own canplaythrough can enable entry.
        if(config.variant==='everest-vp9'&&page==='layers-samples/media-layer-sample.html'){
          if(!await evaluate("document.readyState==='complete'&&navigator.xr?.isSessionSupported('immersive-vr')")){
            await wait(140);continue;
          }
        }
        configured=await evaluate(serialized(configurePage,config));
        await wait(200);continue;
      }
      if(state?.ready||config.passive&&state)break;
      if(i>=12 && /Multiview Unsupported|DEMUXER_ERROR|NO_SUPPORTED_STREAMS|Cannot play this video/i.test(
          (state?.status||'')+' '+(state?.label||'')))break;
    }catch(e){if(!/context|navigat/i.test(e.message))throw e;}
    await wait(120);
  }
  await checkSite(url);
  if(failed)throw failed;
  if(fork){
    proof=await reader.proof(wait,budget);
    for(const key of assets.slice(1))proofByScript[key]=proof.files[key];
    out('verified-fork',page,JSON.stringify(proof));
  }
  if(menuControl&&!menuProof)throw Error('Missing menu module correction proof');
  if(!configured)throw Error('Could not set sample variant');
  if(!state || state.hidden)throw Error('Sample did not load in foreground');
  out('button',JSON.stringify(state));
  const dom=async()=>{
    await checkSite(url);
    const clicked=await evaluate('(()=>{const b=document.querySelector('+JSON.stringify(config.selector)+
      ');if(!b||b.disabled||document.visibilityState!=="visible")return false;b.click();return true})()',true);
    if(!clicked)throw Error('DOM activation unavailable');
  };
  if(packed&&state.ready&&page==='tests/sponza.html'){
    const {warmup}=await import('./packed.mjs');
    await warmup(async expression=>{budget();await checkSite(url);return evaluate(expression);},wait,out);
  }
  if(state.ready){
    await wait(140);
    await checkSite(url);
    state=await evaluate(info);
    if(state?.ready){
      if(process.env.ACTIVATE==='dom'||!state.hit){await dom();activated='dom';}
      else{
        for(const type of ['mousePressed','mouseReleased'])await call('Input.dispatchMouseEvent',{
          type,x:state.x,y:state.y,button:'left',clickCount:1},
          packed&&page==='tests/sponza.html'?Math.min(40000,Math.max(1,deadline-performance.now())):4800);
        activated='mouse';
      }
    }
  }
  const begin=performance.now();
  let sample,frameRate,startedAt;
  let armTrace=process.env.PACIFIC_TRACE_ANCHOR==='1'&&packed==='lod-benchmark';
  const observeGap=sustained?(await import('./gpu-sustain.mjs')).watch():null;
  const stalls=[];
  const query=serialized(snapshot,config);
  let polls=0;
  for(;;){
    const pause=lowAlloc?lowAlloc.delay(sample,!!sustained):300;
    await wait(lowAlloc?Math.min(remaining(deadline),pause):pause);
    ++polls;
    await checkSite(url);
    sample=await evaluate(sustained?
      `Object.assign((${query}),{flight:self.__xrFlight?.()})`:query);
    if(armTrace){
      const load=sample.sessions?.find(s=>s.mode==='immersive-vr')?.firstLoad;
      if(load?.start!==undefined&&load.fps===undefined){
        out('gpu-window',String(load.start));armTrace=false;
      }
    }
    if(observeGap){
      const gap=observeGap(sample.flight);
      if(gap&&stalls.length<8){stalls.push(gap);out('xr-gap',JSON.stringify(gap));}
    }
    if(prism)sample.prism=await evaluate('self.__prism');
    if(original)sample.original=await evaluate('self.__xrOriginal');
    if(config.bench){
      if(sample.frameRate>0)frameRate=sample.frameRate;
      sample.frameRate=frameRate||null;
    }
    const elapsed=performance.now()-begin;
    const request=sample.sessions?.find(x=>x.mode==='immersive-vr'||config.inline&&x.required?.includes('local'));
    if(performance.now()>=deadline){sample.cutoff=true;break;}
    if(!request&&activated==='mouse'&&!sample.activations&&elapsed>800&&sample.visible){
      await dom();activated='mouse-then-dom';continue;
    }
    if(failed)throw failed;
    // Texture decoding may delay immersive entry beyond the normal
    // six-second observation. Start the frame budget only after entry.
    if(packed&&page==='tests/sponza.html'&&elapsed<40000&&request?.status==='requested')continue;
    if(prism){
      if(!state.ready||sample.prism?.done||sample.prism?.error||sample.errors?.length||
         ['ended','rejected'].includes(request?.status)||elapsed>44000)break;
      continue;
    }
    if((packed||nativeReadback)&&!config.bench&&request?.status==='started'){
      startedAt??=elapsed;
      if(elapsed-startedAt<15000&&sample.packed?.frames<30)continue;
    }
    // The separate reads query may see a newer callback than this snapshot.
    if(capture&&(elapsed>18000||sample.packed?.errors?.length||
        (sample.packed?.frames>=24&&await evaluate('self.__gridReads===3'))))break;
    if(finished(config,sample,elapsed,activated!=='none'))break;
  }
  sample.variant=projection?'projection-compat-'+variant:sample.variant||variant;
  if(projection&&!sample.compatibility)throw Error('Compatibility adapter not loaded');
  if(config.bench&&!/Benchmark result|Benchmark failed|Benchmark cancelled/.test(sample.text) &&
     sample.sessions?.some(s=>s.mode==='immersive-vr' && s.status==='started'))sample.cutoff=true;
  sample.activation=activated;
  sample.button=state;
  sample.polyfill=polyfill;
  if(capture){
    try{
      if(room&&!(await evaluate('self.__roomFrames>0')))throw Error('Room shader not exercised');
      if(balanced&&sample.packed.cullBundles!==sample.packed.frames*2)throw Error('Unexpected culling for capture');
      if(localDepth){
        sample.depth=await evaluate('self.__localDepth');
        if(!localDepth.validDepth(sample.depth,lodRun.aa??4,sample.packed.frames))
          throw Error('Local depth missing from capture');
      }
      const {saveCapture}=await import('./quality-capture.mjs');
      const saved=await saveCapture(capture,lodRun,sample,proof,evaluate,proofByScript);
      out('unscored-grid-capture',JSON.stringify(saved));
    }finally{
      if(settleXR&&sample.sessions?.some(x=>x.mode==='immersive-vr'&&['started','ended'].includes(x.status)))
        await awaitExit(url);
      else await evaluate(serialized(endSession));
    }
    return;
  }
  if(destroyControl){
    await checkSite(url);
    sample.variant='quad-destroy-control';
    sample.control=await evaluate(`({
      counts: self.__pacificDestroy || null,
      layers: self.__xrSession?.renderState.layers?.map(x=>x.constructor.name),
      checks: [...document.querySelectorAll('#results li')].map(x=>x.textContent.slice(0,240))
    })`);
    out('control-only',page,JSON.stringify(sample));
    if(!sample.control?.counts)throw Error('Destroy control not installed');
  }else if(packed){
    const {assess}=await import(lod?'./lod.mjs':'./packed.mjs');
    sample.variant=lod?lodRun.variant:fork?'archive-packed-'+packed:
      assets.length>1?'packed-instanced-'+packed:'diagnostic-'+packed;
    if(fork)sample.fork=proof;
    else sample.correction=proof;
    sample.modules=Object.keys(proofByScript);
    if(lod&&sample.packed)sample.packed.timing=await evaluate('self.__xrTiming?.()');
    if(gpuPass){
      sample.variant+='-'+gpuPass;
      if(gpuPass.startsWith('profile'))sample.gpuPass=await evaluate('self.__xrGPU?.()');
    }
    if(lodRun?.quality)sample.quality=lodRun.quality;
    sample.checks=assess(sample,assets.slice(1),packed,lodScale,lodEncoder,mesh,queue,gpuPass,lodRun?.quality,lodRun?.aa);
    if(prime){
      sample.variant+='-prime2';
      sample.prime=await evaluate('self.__xrPrime');
      sample.checks.prime=sample.prime?.complete===true&&sample.prime.delivered===2;
      sample.checks.ok=sample.checks.ok&&sample.checks.prime;
    }
    if(balanced){
      sample.checks.cull=sample.packed.cullBundles===sample.packed.frames*2;
      sample.checks.ok=sample.checks.ok&&sample.checks.cull;
    }
    if(room){
      sample.variant+='-room-'+room;
      sample.room={mode:room,frames:await evaluate('self.__roomFrames||0')};
      sample.checks.room=sample.room.frames>=15&&sample.room.frames>=sample.packed.frames*0.8;
      sample.checks.ok=sample.checks.ok&&sample.checks.room;
    }
    if(localDepth){
      sample.depth=await evaluate('self.__localDepth');
      sample.checks.depth=localDepth.validDepth(sample.depth,lodRun.aa??4,sample.packed.frames);
      sample.checks.ok=sample.checks.ok&&sample.checks.depth;
    }
    if(queueTiming){
      sample.variant+='-queue-timing';
      const q=sample.queueTiming=await evaluate('self.__xrQueueTiming?.()');
      const first=sample.sessions?.find(s=>s.mode==='immersive-vr')?.firstLoad;
      sample.checks.queueTiming=!!q&&!q.invalid&&q.samples===q.attempts&&q.samples===first?.frames;
      sample.checks.ok=sample.checks.ok&&sample.checks.queueTiming;
    }
    if(lowAlloc){
      sample.variant+='-compact-observer';
      sample.observer={mode:meter,polls};
    }
    if(sustained){
      sample.variant+='-60s';
      sample.stalls=stalls;
      sample.minute=await evaluate('self.__xrSustain?.()');
      const first=sample.sessions?.find(s=>s.mode==='immersive-vr')?.firstLoad;
      const w=sample.minute?.windows[0];
      sample.checks.minute=!!sample.minute?.complete&&w.frames===first?.frames&&w.ms===first?.ms;
      sample.checks.ok=sample.checks.ok&&sample.checks.minute;
    }
    out('control-only',page,JSON.stringify(sample));
    if(!sample.checks.ok)process.exitCode=1;
  }else if(prism){
    sample.variant='prism-webgpu-'+(prismOptions.check?'readback':'timing');
    sample.correction=proof;
    sample.checks=prism.assess(sample,prismOptions);
    out('control-only',page,JSON.stringify(sample));
    if(!sample.checks.ok)process.exitCode=1;
  }else if(sourceControl){
    sample.variant='corrected-source'+(sample.variant==='bunny'?'-bunny':'');
    sample.correction=proof;
    if(nativeReadback){
      const {assess}=await import('./packed.mjs');
      sample.variant='corrected-source-native-readback';
      sample.checks=assess(sample,[],'scene');
      sample.checks.ok=sample.checks.ok&&sample.checks.native===true;
      if(!sample.checks.ok)process.exitCode=1;
    }
    if(menuControl){
      sample.variant='corrected-source-menu-bunny';
      sample.menuCorrection=menuProof;
    }
    out('control-only',page,JSON.stringify(sample));
  }else if(original){
    await evaluate('self.__xrOriginalStop?.()');
    sample.variant='original-frames';
    out('control-only',page,JSON.stringify(sample));
    if(!sample.original?.samples||sample.original?.frames<2||sample.original?.error||
       (config.media?!(sample.video?.layer?.active&&sample.video.layer.presented>0):
        !(sample.video?.uploads>1&&sample.video?.callbacks>1))||
       !sample.sessions?.some(s=>s.mode==='immersive-vr'&&s.completed>0))process.exitCode=1;
  }else if(variant==='everest-vp9'){
    const {assessMedia}=await import('./codec-probe.mjs');
    sample.checks=assessMedia(sample);
    out('control-only',page,JSON.stringify(sample));
    if(!sample.checks.pass){
      out('media-failure',page,sample.checks.failures.join(', '));
      process.exitCode=1;
    }
  }else out('result',page,JSON.stringify(sample));
  if(sample.sessions?.some(x=>x.mode==='immersive-vr' && x.status==='requested'))
    throw Error('Unresolved immersive request');
  if(settleXR&&sample.sessions?.some(x=>x.mode==='immersive-vr'&&['started','ended'].includes(x.status)))
    await awaitExit(url);
  else await evaluate(serialized(endSession));
  await wait(130);
}
try{
  await connect();
  if(focus){
    await call('Emulation.setFocusEmulationEnabled',{enabled:true});
    out('control-only','focus emulation enabled for this media document');
  }
  if(codecProbeEnabled){
    const {codecProbe}=await import('./codec-probe.mjs');
    await call('Media.enable').catch(e=>out('Media.enable',e.message));
    await ensureVisible();
    for(const item of [null,'everest.mp4','deps/small-avc.mp4','deps/small-vp9.mp4','deps/everest-vp9.webm']){
      budget();
      await checkSite();
      out('codec-probe',JSON.stringify(await evaluate(serialized(codecProbe,root.href,item))));
    }
  }
  if(probeMV){
    await checkSite();
    const expression=fs.readFileSync(new URL('./multiview-probe.js',import.meta.url),'utf8');
    out('multiview-probe',JSON.stringify(await evaluate(expression)));
    if(process.env.PACIFIC_WG_PROBE==='1'){
      const wg=fs.readFileSync(new URL('./view-instancing-probe.js',import.meta.url),'utf8');
      out('view-instancing-probe',JSON.stringify(await evaluate(wg,false,Math.min(12000,remaining(deadline)))));
    }
  }else for(const config of plan)await run(config);
}catch(e){out('ERROR',pg,e.message);process.exitCode=1;}
finally{
  if(controlID){
    try{await call('Page.removeScriptToEvaluateOnNewDocument',{identifier:controlID},2000);}
    catch(e){out('control cleanup failed',e.message);process.exitCode=1;}
  }
  if(reader&&ws?.readyState===1){
    try{await call('Network.setCacheDisabled',{cacheDisabled:false},2000);await call('Network.disable',{},2000);}
    catch(e){out('Network cleanup failed',e.message);process.exitCode=1;}
  }
  if(sourceControl&&ws?.readyState===1){
    try{await call('Fetch.disable',{},2000);}
    catch(e){out('Fetch cleanup failed',e.message);process.exitCode=1;}
  }
  if(granted){
    try{await call('Browser.resetPermissions',{},2000);out('permissions reset');}
    catch(e){out('permission cleanup failed',e.message);process.exitCode=1;}
  }
  if(focus&&ws?.readyState===1){
    try{await call('Emulation.setFocusEmulationEnabled',{enabled:false},2000);}
    catch(e){out('focus cleanup failed',e.message);process.exitCode=1;}
  }
  ws?.close();
  try{adb('forward','--remove','tcp:'+port);}
  catch(e){out('ADB forward cleanup failed',e.message);process.exitCode=1;}
}
