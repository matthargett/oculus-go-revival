// SPDX-License-Identifier: BSD-3-Clause
export const media = ['webgpu/media-layer-sample.html', 'layers-samples/media-layer-sample.html'];
export const gpuLayers = ['quad','cylinder','cube','equirect'].map(name=>'webgpu/'+name+'-layer.html');
const spacewarp='layers-samples/input-selection-spacewarp.html';

export function spec(page,variant='default') {
  const valid=variant==='default' || ['bunny','everest-vp9'].includes(variant) && media.includes(page)
    || ['no-msaa','no-ripple','neither'].includes(variant) && page==='webgpu/input-selection-benchmark.html'
    || variant==='no-spacewarp' && page===spacewarp
    || variant==='tracking' && page==='inline-stereo.html'
    || ['stereo','no-projection'].includes(variant) && gpuLayers.includes(page);
  if (!valid) throw Error('Unexpected variant for '+page);
  const bench=page===spacewarp || page==='webgpu/input-selection-benchmark.html';
  const inline=page==='inline-stereo.html';
  const destroy=page==='layers-samples/destroy-layer.html';
  const probe=page==='probe.html';
  const passive=inline&&variant==='default';
  return {page,variant,bench,inline,passive,destroy,probe,media:media.includes(page),
    redraw:gpuLayers.includes(page),
    selector:passive?'':inline?'#requestTracking':bench?'#benchmark_button':probe?'button':
      '#xr-button, button.webvr-ui-button, #enter-vr, button[title="Enter VR"]'};
}

export function sampleRoot(tab,allowed,fork=false) {
  try {
    if(tab.type!=='page')return null;
    const u = new URL(tab.url);
    const m = u.pathname.match(/^\/([a-f0-9]{8}-(?:[a-f0-9]{4}-){3}[a-f0-9]{12})\/(.+)$/);
    if (!m || !allowed.has(m[2]) || u.origin!=='http://127.0.0.1:37919' ||
        u.username || u.password || (u.search && !(fork&&u.search==='?packed=1'))) return null;
    return new URL('/'+m[1]+'/',u);
  } catch {return null;}
}

// The following helpers execute in the page. Never use a caller-supplied
// selector or change the disabled attribute to launch an unavailable control.
export function configurePage(config) {
  if (document.readyState!=='complete')return false;
  if(['bunny','everest-vp9'].includes(config.variant)){
    const vp9=config.variant==='everest-vp9';
    const select=document.querySelector('select');
    if(!select?.options?.length)return false;
    const option=select.options[0];
    const url=new URL(vp9?'../deps/everest-vp9.webm':'../media/video/bbb-sunflower-540p2-1min.webm', location.href).href;
    if (option.value===url) return true;
    option.textContent=vp9?'TRANSCODE Everest VP9 1440x1440 top/bottom':'SUBSTITUTE Big Buck Bunny 960x1080 top/bottom';
    option.value=url;
    option.dataset.layout='stereo-top-bottom';
    select.selectedIndex=0;
    select.dispatchEvent(new Event('change',{bubbles:true}));
    return true;
  }
  if(['no-msaa','no-ripple','neither'].includes(config.variant)){
    // Trigger one preview rebuild at a time. The page temporarily disables controls.
    for (const [id,wanted] of [['do_antialias',config.variant==='no-ripple'],
                               ['use_ripple',config.variant==='no-msaa']]){
      const box=document.getElementById(id);
      if(!box||box.disabled)return false;
      if(box.checked!==wanted){box.click();return false;}
    }
    return true;
  }
  const knob={'no-spacewarp':'use_space_warp',stereo:'layer-is-stereo','no-projection':'use-projection-layer'}[config.variant];
  if(!knob) return false;
  const box=document.getElementById(knob);
  if(!box)return false;
  if(box.disabled)return config.fork===true&&config.variant==='no-spacewarp'&&!box.checked;
  const target=config.variant==='stereo';
  if(box.checked!==target)box.click();
  return box.checked===target;
}

export function inspect(config,href) {
  if(location.href.split('#')[0]!==href)return null;
  if(document.visibilityState!=='visible')return {hidden:true};
  const status=document.querySelector('#benchmark_status,#stereoStatus,#status,#mv-status')?.textContent.trim().slice(-230);
  const info={status,ready:false};
  if(config.passive)return info;
  const b=document.querySelector(config.selector);
  if(!b)return {...info,noButton:true};
  b.scrollIntoView({block:'center'});
  const r=b.getBoundingClientRect();
  const x=r.left+r.width*.5,y=r.top+r.height*.5;
  const label=b.innerText.trim().slice(0,210);
  const ready=!b.disabled&&r.width>0&&r.height>0&&
      !/not found|not supported|unavailable|checking|unsupported|disabled|loading|play video|cannot play|exit/i.test(label);
  return {...info,x,y,label,ready,disabled:b.disabled,hit:b.contains(document.elementFromPoint(x,y))};
}

export function snapshot(config) {
  const report=window.__xrprobe;
  const text=(document.querySelector('#benchmark_status,#stereoStatus,#status,#mv-status')?.innerText ||
              document.body?.innerText || '').slice(-320);
  const nativeMedia=typeof window.XRMediaBinding?.prototype?.createEquirectLayer==='function';
  const sample={...report,text,visible:document.visibilityState==='visible',mediaBinding:nativeMedia};
  if(config.videoStats)sample.video=window.__xrVideoStats?.();
  if(config.projection)sample.compatibility=window.__pacificProjection;
  if(config.bench){
    if(config.page==='webgpu/input-selection-benchmark.html'){
      sample.msaa=document.getElementById('do_antialias')?.checked;
      sample.ripple=document.getElementById('use_ripple')?.checked;
    }
    sample.spacewarp=document.querySelector('#spacewarp-status')?.textContent.slice(-180);
    sample.frameRate=window.__xrSession?.frameRate;
  }
  if (config.page==='layers-samples/eqrt-video.html' &&
      document.querySelector('summary')?.textContent.includes('SUBSTITUTE'))sample.variant='bunny';
  return sample;
}

// Some samples call end themselves before the end event reaches us.
export async function endSession() {
  const session=window.__xrSession;
  if(!session)return;
  try {await session.end();}
  catch(e){if(e.name!=='InvalidStateError')throw e;}
}

export function finished(config,s,elapsed,clicked) {
  const x=s.sessions?.findLast(x=>x.mode===(config.inline?'inline':'immersive-vr') &&
    (config.variant!=='tracking'||x.required?.includes('local')));
  if(x?.status==='rejected'||x?.status==='ended')return true;
  if(config.inline)return (x?.completed>0 || elapsed>=3500);
  if(!clicked)return true;
  if(!x)return elapsed>=2500;
  if(config.bench)return /Benchmark result|Benchmark failed|Benchmark cancelled/.test(s.text)||elapsed>=210000;
  if(config.destroy)return /Destroy test complete|does not implement destroy/.test(s.text)||elapsed>=14000;
  if(config.projection)return s.compatibility?.errors?.length>0||/Error:/.test(s.text)||
      (s.compatibility?.submitted>=15&&s.compatibility.validated>=1&&/needsRedraw cleared/.test(s.text))||elapsed>=15000;
  if(config.redraw)return /needsRedraw cleared|Error:/.test(s.text)||elapsed>=10000;
  if(config.probe)return /30-stereo-submissions/.test(s.text)||elapsed>=10000;
  if(config.videoStats&&(config.variant==='everest-vp9'||config.original&&config.media))
    return x.completed>=15&&s.video?.layer?.elapsed>=3000&&s.video.layer.presented>0||elapsed>=18000;
  if(config.videoStats)return x.completed>=15&&s.video?.elapsed>=3000||elapsed>=10000;
  if(config.media)return x.completed>=15||elapsed>=10000;
  return (x.stereo>=15&&x.completed>=15)||elapsed>=6500;
}
