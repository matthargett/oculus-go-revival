#!/usr/bin/env python3
"""Offline Prism report. Read only fixed run directories and explicitly selected fields."""
import argparse
import base64
import json
import math
import re
import struct
from pathlib import Path
from statistics import mean, median

PATHS = {
    "gles": ("OpenGL ES", "native GL_OVR_multiview2"),
    "pixel": ("Pixel Vulkan", "Vulkan 1.1 native multiview enabled mask=3"),
    "dawn": ("Dawn", "Dawn ready"),
}
CPU = ("cycles", "instructions", "branch_misses", "l1d_refills", "branches")
GPU = ("tp_l1_requests", "tp_l1_misses", "sp_busy_cycles", "sp_stall_tp", "fs_texture",
       "fs_full_alu", "fs_half_alu", "ic_l1_requests", "ic_l1_misses", "uche_tp_beats")


def require(ok, why):
    if not ok:
        raise ValueError(why)


def read_image(path):
    # Accept only screencap's PNG chunks. Avoid silently embedding text, EXIF or trailer data.
    png = path.read_bytes()
    require(png[:8] == b"\x89PNG\r\n\x1a\n", "invalid PNG")
    offset = 8
    while offset < len(png):
        length, chunk = struct.unpack_from(">I4s", png, offset)
        require(chunk in (b"IHDR", b"sBIT", b"IDAT", b"IEND"), "unexpected PNG metadata")
        offset += length + 12
        if chunk == b"IEND":
            break
    require(offset == len(png) and chunk == b"IEND", "truncated or appended PNG")
    return base64.b64encode(png).decode("ascii")


def profile(path, origin, elapsed):
    text = path.read_text()
    match = re.search(r"^start=([\d.]+) duration=([\d.]+)", text, re.M)
    require(match, "missing profile timing")
    start, duration = map(float, match.groups())
    start -= origin / 1e9
    require(0 <= start < start + duration <= elapsed, "profile outside measured window")
    values = {}
    for scope, keys in [("cpu", CPU), ("gpu", GPU)]:
        for key in keys:
            m = re.search(rf"^{scope}\.{key}=(\d+)(?: active=([\d.]+))?\s*$", text, re.M)
            if m:
                values[key] = int(m[1])
                if m[2]:
                    values[key + "_active"] = float(m[2])
    flags = set()
    for x, y in [("tp_l1_requests", "tp_l1_misses"), ("ic_l1_requests", "ic_l1_misses")]:
        if x in values and y in values and values[y] >= .999 * values[x]:
            flags.update([x, y])
    for key in ("fs_texture", "fs_full_alu", "fs_half_alu"):
        if key in values and "sp_busy_cycles" in values and math.isclose(
                values[key], values["sp_busy_cycles"], rel_tol=.001):
            flags.update([key, "sp_busy_cycles"])
    return dict(offset=round(start, 3), duration=duration, values=values, suspect=sorted(flags))


def read(root, api, hz, step):
    label, signature = PATHS[api]
    name = api + str(hz) + ("-half" if step == 2 else "")
    d = root / name
    if not d.exists():
        return None
    log = (d / "scene.log").read_text()
    require(f"request={hz} result=0 interval={step}" in log and signature in log,
            "unexpected renderer or cadence in " + name)
    dimensions = set(re.findall(r"\brender=(\d+)x(\d+)x2 resolve=1024 FFR=([01])\b", log))
    require(len(dimensions) == 1, "missing or ambiguous scene size in " + name)
    inner, height, ffr = map(int, dimensions.pop())
    require(inner == height and inner in (320, 352, 384, 416, 448, 512, 640, 768, 1024)
            and ffr == (inner < 1024), "unexpected scene size or FFR in " + name)
    lighting = "lighting=dual ssgi=6 volume=analytic" in log
    require(lighting or "lighting=" not in log, "unknown lighting mode in " + name)
    saved = json.loads((d / "result.json").read_text())
    rows = [dict(w.split("=", 1) for w in s.split())
            for s in (d / "frames.log").read_text().splitlines() if s.strip()]
    for i, row in enumerate(rows):
        row["n"], row["ns"] = int(row["n"]), int(row["ns"])
        us = row["us"] = list(map(int, row["us"].split(",")))
        require(len(us) == 60 and min(us) > 0, "bad interval batch")
        if i:
            dt = row["ns"] - rows[i-1]["ns"]
            require(row["n"] == rows[i-1]["n"] + 60 and abs(sum(us)*1000 - dt) <= 30000,
                    "noncontiguous timestamps")
    # Match the collector's first complete boundary at least ten seconds in.
    i = next(i for i, r in enumerate(rows) if r["ns"] - rows[0]["ns"] >= 10**10)
    n, start = rows[i]["n"], rows[i]["ns"]
    sample = rows[i+1:i+1+int(saved["frames"])//60]
    require(sample and all(float(r["hz"]) == hz for r in sample), "changed refresh")
    elapsed = (sample[-1]["ns"] - start)/1e9
    monitor = [x for x in json.loads((d / "monitor.json").read_text()) if n <= x["n"] <= sample[-1]["n"]]
    require(monitor and all(int(m["hz"]) == hz for m in monitor), "panel mode mismatch")
    busy = [int(m["gpu_busy"].split("%")[0]) for m in monitor]
    clocks = [m["gpu_hz"] / 1e6 for m in monitor]
    battery = [float(m["battery_c"]) for m in monitor]
    buckets = [[] for _ in range(math.ceil(elapsed))]
    outliers, ms = [], []
    prev = 0
    for row in sample:
        end = row["ns"] - start
        cumulative, total = 0, sum(row["us"])
        for us in row["us"]:
            cumulative += us
            # Anchor to each batch timestamp to limit microsecond rounding drift.
            now = prev + round((end - prev) * cumulative / total)
            buckets[(now-1)//10**9].append(us/1000)
            ms.append(us/1000)
            if us * hz > 1_500_000 * step:
                outliers.append([round(now/1e9, 6), us/1000])
        prev = end
    p = sorted(ms)
    count = len(p)
    period = 1000 / hz
    result = dict(hz=hz, frames=count, seconds=round(elapsed, 3), fps=round(count/elapsed, 3),
                  median_ms=median(p), p95_ms=p[(95*count-1)//100], p99_ms=p[(99*count-1)//100],
                  max_ms=p[-1], over_1_5_periods=sum(t > 1.5*period for t in ms),
                  over_2_5_periods=sum(t > 2.5*period for t in ms), panel_samples=len(monitor),
                  max_throttled=max(int(r["throttled"]) for r in sample),
                  battery_range_c=[min(battery), max(battery)])
    for key in ("early", "stale", "tears"):
        result[key+"_per_s"] = round(mean(float(r[key]) for r in sample), 3)
    for key, val in result.items():
        require(saved[key] == val, f"{name} inconsistent {key}")
    bins = [[len(b), median(b), sorted(b)[(99*len(b)-1)//100]] if b else [0, None, None]
            for b in buckets]
    return dict(**result, step=step, api=api, label=label, bins=bins, spikes=outliers,
                inner=inner, lighting=lighting,
                busy=[min(busy), median(busy), max(busy)], clocks=[min(clocks), max(clocks)],
                profile=profile(d/"profile.log", start, elapsed), png=read_image(d/"eyes.png"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runs", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    runs = [read(args.runs, api, hz, 1) for hz in (60, 72) for api in PATHS]
    runs.append(read(args.runs, "pixel", 72, 2))
    runs = [r for r in runs if r is not None]
    require(runs, "no recognized run directories")
    require(len({(r["inner"], r["lighting"]) for r in runs}) == 1,
            "mixed scene sizes or lighting modes, use one directory per comparison")
    payload = json.dumps(runs, separators=(",", ":"), allow_nan=False).replace("<", "\\u003c")
    args.output.write_text(HTML.replace("/*DATA*/", payload), encoding="utf-8")
    print(f"{len(runs)} runs verified. Wrote {args.output}")


HTML = r"""<!doctype html>
<html lang="en"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; img-src data:; style-src 'unsafe-inline'; script-src 'unsafe-inline'">
<title>Prism · Oculus Go frame pacing</title>
<style>
:root{color-scheme:dark;--bg:#0c131d;--paper:#121e2b;--line:#2c3948;--ink:#f1f5f8;--quiet:#afbed0;--mint:#69e0c9;--peach:#ffb988;--violet:#c5aeff;--alert:#ff998a}
*{box-sizing:border-box}
body{margin:0;background:linear-gradient(140deg,#17293855,transparent 630px),var(--bg);color:var(--ink);font:15px/1.5 -apple-system,BlinkMacSystemFont,"Segoe UI",sans-serif;font-variant-numeric:tabular-nums}
main{width:min(1140px,94%);margin:auto;padding:30px 0 46px}
.row,.top,.legend,.tiles{display:flex;align-items:center;justify-content:space-between;gap:14px;flex-wrap:wrap}
.top{border-bottom:1px solid var(--line);padding-bottom:18px;font-weight:580}
.brand{display:flex;align-items:center;gap:10px;letter-spacing:.16em;font-size:.94rem}
small,p,figcaption,.legend,footer,.hint{color:var(--quiet)}
small,.legend,.hint,figcaption,footer{font-size:13px}
h1,h2,h3,p,figure{margin:0}
h1{font-size:clamp(32px,4.2vw,55px);letter-spacing:-.045em;line-height:1.08;margin:12px 0 14px}
h2{font-size:22px;letter-spacing:-.025em}
h3{font-size:16px}
.head{padding:24px 0 26px;display:grid;grid-template-columns:1.4fr 1fr;align-items:center;gap:5%}
.head p{font-size:16px;max-width:59ch;line-height:1.6}
.eyebrow{font-size:11px;font-weight:700;color:var(--mint);text-transform:uppercase;letter-spacing:.15em}
.tiles{justify-content:flex-start;margin-top:22px;gap:8%}
.tiles b{display:block;font-size:25px;letter-spacing:-.03em;line-height:1.25}
figure{min-width:0}
img{display:block;width:100%;height:auto}
figcaption{margin-top:6px;text-align:center}
button,select,summary{color:var(--ink);font:inherit;cursor:pointer}
button{padding:0;background:none;border:none}
select{background:#1c2b3b;padding:8px 10px;border:1px solid #44566a;border-radius:8px;max-width:100%;font-size:14px}
:focus-visible{outline:3px solid var(--peach);outline-offset:3px}
#preview{width:100%;position:relative;border-radius:14px;overflow:hidden;background:#000;border:1px solid var(--line)}
#preview span{position:absolute;right:9px;top:8px;background:#111b29ca;padding:3px 9px;border-radius:6px;font-size:12px}
dialog{width:min(96vw,1540px);border:1px solid var(--line);border-radius:16px;background:#070c13;color:var(--ink)}
dialog::backdrop{background:#000b}
dialog img{max-height:78vh;object-fit:contain}
section,details{margin-top:18px;border:1px solid var(--line);border-radius:15px;background:var(--paper);overflow:hidden}
.pad{padding:20px 23px}
.scroll{overflow:auto}
table{width:100%;border-collapse:collapse;font-size:14px;white-space:nowrap;text-align:right}
th,td{padding:10px 14px;border-bottom:1px solid var(--line)}
th{font-weight:550}
th:first-child,td:first-child{text-align:left;padding-left:22px}
th:last-child,td:last-child{padding-right:22px}
thead th{color:var(--quiet);font-size:12px;background:#0f1925}
tbody tr:last-child>*{border-bottom:none}
tbody tr[data-run]{cursor:pointer}
tr[data-run]:hover{background:#26394a}
tr[data-run][aria-current=true]{background:#1c393e;box-shadow:inset 3px 0 var(--mint)}
[data-run] th button{font-weight:600;color:var(--accent)}
[data-run] th button::before{content:"";width:.6em;height:.6em;display:inline-block;border-radius:50%;background:currentColor;margin-right:10px}
tbody .group th{font-size:12px;font-weight:650;letter-spacing:.06em;color:#a4c2d5;background:#172638;text-transform:uppercase;padding-block:8px}
tbody .group.half th{color:var(--peach);background:#30292b}
.note{padding:14px 22px;color:var(--quiet);font-size:13px;border-top:1px solid var(--line)}
b{font-weight:640}
.accent{color:var(--mint)}
.alert{color:var(--alert)}
.legend{justify-content:flex-start;gap:8px 18px;margin:14px 0 4px}
.legend i{display:inline-block;width:16px;vertical-align:middle;border-top:3px solid;margin-right:6px}
#plot{width:100%;display:block;height:224px;touch-action:pan-y;cursor:crosshair}
input[type=range]{display:block;width:calc(100% - 58px);margin-left:45px;accent-color:var(--mint)}
output{display:block;text-align:center;font-size:14px;margin:12px 0 0}
.facts{display:grid;grid-template-columns:repeat(auto-fit,minmax(160px,1fr));gap:18px 12px;margin-top:18px;padding-top:18px;border-top:1px solid var(--line)}
.facts span{display:block;font-size:13px;color:var(--quiet)}
.facts b{font-size:17px;letter-spacing:-.015em}
summary{font-size:18px;font-weight:600;list-style-position:inside;padding:17px 22px}
summary:hover{background:#18283a}
details p{padding:0 22px 15px;font-size:14px}
details th,details td{padding:9px 12px;font-size:13px}
details th:first-child{position:sticky;left:0;background:#142230}
details td.half,details thead th.half{border-left:2px solid #78544a}
details .raw{padding-top:16px}
footer{margin-top:18px;line-height:1.65}
@media(max-width:775px){
 main{padding-top:18px}.head{display:block}.head p{font-size:15px}figure{max-width:450px;margin:20px auto 0}
 .head{padding-bottom:0}.pad{padding:17px 15px}.tiles{justify-content:space-between;gap:10px}.tiles b{font-size:21px}
 th,td{font-size:13px;padding:10px}.note,summary,details p{padding-inline:15px}
 #overview th:first-child{position:sticky;left:0;background:#142230;padding-left:14px}
 #overview [aria-current=true] th{background:#1c393e}
 #overview th[colspan]{position:static}
 .facts{grid-template-columns:1fr 1fr}.facts b{font-size:15px}.top small{font-size:12px}
}
</style></head>
<body><main>
<header class="top">
 <div class="brand"><svg width="30" height="28" viewBox="0 0 30 28" aria-hidden="true"><path fill="#69e0c9" d="M15 0 0 23 15 16Z"/><path fill="#32aaa7" d="M15 0 30 23 15 16Z"/><path fill="#ffbb90" d="M0 23 15 16 30 23 15 28Z"/></svg>PRISM</div>
 <small>Oculus Go &nbsp; / &nbsp; Adreno 530 &nbsp; / &nbsp; Android 7.1</small>
</header>
<noscript>This offline report needs JavaScript for the local tables and charts.</noscript>
<div class="head">
 <div><div class="eyebrow" id="mode"></div>
 <h1>Stereo frame pacing</h1><p id="lead"></p>
 <div class="tiles" id="summary"></div></div>
 <figure><button id="preview" aria-label="Enlarge selected stereo capture"><img id="photo" alt="Prism stereo scene with illuminated arches, pyramids and a checkerboard floor" width="2560" height="1440"><span>Enlarge ↗</span></button><figcaption id="caption"></figcaption></figure>
</div>
<section>
 <div class="pad row"><h2>Run comparison</h2><small>Choose a row to inspect the run below</small></div>
 <div class="scroll" tabindex="0" role="region" aria-label="Scrollable renderer comparison">
 <table id="overview"><thead><tr><th>Renderer</th><th>Returns/s</th><th>Median ms</th><th>P95 ms</th><th>P99 ms</th><th>Peak ms</th><th>Over 1.5×</th><th>Stale/s</th><th>GPU busy</th><th>GPU MHz</th></tr></thead><tbody id="rows"></tbody></table>
 </div>
 <div class="note" id="scope"></div>
</section>
<section class="pad">
 <div class="row"><h2>Time between submit returns</h2>
 <select id="picker" aria-label="Select the run to inspect"></select></div>
 <div class="legend">
 <span><i style="color:var(--mint)"></i>Median</span>
 <span><i style="color:var(--violet)"></i>P99</span>
 <span><i style="border-top:2px dashed"></i>App target</span>
 <span><b class="alert">◆</b> Over 1.5×</span>
 <span><i style="border-top:10px solid #385063"></i>Counter window</span>
 </div>
 <svg id="plot" role="img" aria-label="Submit-return intervals in milliseconds by elapsed second"></svg>
 <input type="range" id="cursor" min="0" value="0" step="1" aria-label="Inspect one elapsed second">
 <output id="readout" for="cursor" aria-live="polite"></output>
 <div class="facts" id="facts"></div>
</section>
<details open>
 <summary>CPU counters · Render thread</summary>
 <p>User-mode events on one thread during a separate sample within each run. Rates are in millions per second. A missing branch total prevents calculation of a branch miss percentage.</p>
 <div class="scroll" tabindex="0" role="region" aria-label="CPU comparison"><table id="cpu"></table></div>
 <div class="note">Counts are scaled by enabled time over running time. CPU work on other threads, kernel activity and compositor CPU costs fall outside this sample.</div>
</details>
<details>
 <summary>GPU counters · Device-wide</summary>
 <p>Raw KGSL deltas over the counter window include the compositor and other GPU clients. These diagnostic counters can alias. A <b class="alert">◆</b> flags cache misses at or above 99.9% of requests or fragment readings within 0.1% of shader busy cycles. Treat all channels as unverified.</p>
 <div class="scroll" tabindex="0" role="region" aria-label="GPU counter comparison"><table id="gpu"></table></div>
 <p class="raw">The separate GPU busy percentage is the median of sparse driver samples. Clock speeds differ between runs. Neither source establishes per-app GPU time, utilization headroom, cache hit rates or power consumption.</p>
</details>
<footer>
 <b>Method.</b> One run per setting. <span id="resolution"></span> OpenGL ES uses multiview, Pixel Vulkan uses the private Pixel XL driver and Dawn uses its OpenGL ES backend. Each window starts on a 60-return batch boundary after at least 10 s of warm-up. Chart buckets use the measured monotonic clock and include the final partial second. P95 and P99 use nearest rank.<br>
 <b>Scope.</b> Submission cadence can include waits. It cannot establish scanout, unique displayed frames, input latency or GPU execution time. Stale, early and tear values average sampled runtime rates and can overlap. Throttle status is a sampled flag. The battery sensor measures battery temperature. No optical or power measurement was taken. Short sequential runs on one device cannot establish sustained thermal behavior.
</footer>
<dialog id="zoom"><div class="row"><span id="zoomTitle"></span><button id="close">Close ×</button></div><img id="large" alt="Enlarged stereo capture of the selected run"></dialog>
</main><script>
const runs=/*DATA*/;
const $=id=>document.getElementById(id), fmt=(n,p=3)=>n.toFixed(p), num=n=>n.toLocaleString('en-US'),
      color={gles:'#69e0c9',pixel:'#ffb988',dawn:'#c5aeff'},
      between=([a,b])=>a===b?String(a):a+'–'+b,
      title=r=>r.label+' · '+r.hz+' Hz'+(r.step===2?' · half rate':''),
      tile=(v,s)=>'<div><b>'+v+'</b><small>'+s+'</small></div>',
      fact=(s,v)=>'<div><span>'+s+'</span><b>'+v+'</b></div>';
const {inner,lighting}=runs[0], half=runs.find(r=>r.step===2),
      long=runs.reduce((s,r)=>s+r.spikes.length,0), frames=runs.reduce((s,r)=>s+r.frames,0),
      stale=Math.max(...runs.map(r=>r.stale_per_s)),
      error=Math.max(...runs.map(r=>Math.abs(r.fps*r.step/r.hz-1)))*100;
$('mode').textContent='OpenXR · '+(lighting?'Two lights · SSGI · Volumetric shadows':'Original scene');
$('lead').textContent='Across '+runs.length+(runs.length===1?' run':' runs')+', '+num(long)+' of '+num(frames)+' intervals exceeded 1.5 times the app target. '+
 (stale>=1?'The highest sampled stale rate averaged '+fmt(stale,2)+'/s. Return cadence alone can hide repeated images.':
 'Mean return rates were within '+fmt(Math.ceil(error*100)/100,2)+'% of each app target.');
$('summary').innerHTML=tile(inner+' × '+inner,'Scene per eye')+tile('1024 × 1024','Output per eye')+
 tile(inner<1024?'Fixed':'Off','Foveation');
$('scope').textContent='Stale/s is a VrApi counter. Even at target returns per second the compositor can reuse an earlier image. GPU busy is the sample median.'+
 (half?' Interval 2 targets one app return every two panel periods. '+num(half.over_1_5_periods)+' intervals exceeded 1.5 panel periods. '+num(half.spikes.length)+' exceeded 1.5 app periods.':'');
$('resolution').textContent='The app reported '+inner+' × '+inner+' per eye resolved to 1024 × 1024. '+
 (inner<1024?'The shader concentrates samples near the view center.':'Fixed foveation was disabled.')+
 (lighting?' Each renderer logged two lights, six screen-space bounce samples and analytic volumetric shadows.':'');
let list='';
runs.forEach((r,i)=>{
 const prev=runs[i-1];
 if(!prev||prev.hz!==r.hz||prev.step!==r.step) list+='<tr class="group '+(r.step===2?'half':'')+'"><th colspan="10">'+r.hz+' Hz panel &nbsp; / &nbsp; '+(r.step===2?'Half rate · interval 2':'Full rate · interval 1')+' &nbsp; / &nbsp; '+fmt(1000*r.step/r.hz,2)+' ms target</th></tr>';
 list+='<tr data-run="'+i+'" style="--accent:'+color[r.api]+'"><th scope="row"><button aria-label="Inspect '+title(r)+'">'+r.label+'</button></th>';
 list+=[r.fps,r.median_ms,r.p95_ms,r.p99_ms,r.max_ms].map(n=>'<td>'+fmt(n)+'</td>').join('');
 list+='<td class="'+(r.spikes.length?'alert':'')+'">'+r.spikes.length+'</td><td>'+fmt(r.stale_per_s)+'</td><td>'+r.busy[1]+'%</td><td>'+between(r.clocks)+'</td></tr>';
 $('picker').add(new Option(title(r),i));
});
$('rows').innerHTML=list;
const triggers=document.querySelectorAll('[data-run]');
triggers.forEach((el,i)=>el.onclick=()=>choose(i));
function counters(id,fields){
 let s='<thead><tr><th scope="col">Event</th>'+runs.map(r=>'<th scope="col" class="'+(r.step===2?'half':'')+'">'+({gles:'GLES',pixel:'Vulkan',dawn:'Dawn'}[r.api])+' '+r.hz+(r.step===2?' ½':'')+'</th>').join('')+'</tr></thead><tbody>';
 const row=(label,values)=>'<tr><th scope="row">'+label+'</th>'+values.map((v,i)=>'<td class="'+(runs[i].step===2?'half':'')+'">'+v+'</td>').join('')+'</tr>';
 s+=row('Sample duration',runs.map(r=>fmt(r.profile.duration)+' s'));
 for(const [key,label] of Object.entries(fields)){
  s+=row(label,runs.map(r=>{
   let p=r.profile, n=p.values[key],flag=p.suspect.includes(key);
   if(n===undefined)return '<span class="hint">N/A</span>';
   if(id==='cpu')return fmt(n/p.duration/1e6);
   return (flag?'<span class="alert" aria-label="Suspect value">◆ </span>':'')+num(n);
  }));
 }
 $(id).innerHTML=s+'</tbody>';
}
counters('cpu',{cycles:'Cycles · M/s',instructions:'Instructions · M/s',l1d_refills:'L1D refills · M/s',branch_misses:'Branch misses · M/s',branches:'Branches · M/s'});
counters('gpu',{sp_busy_cycles:'Shader busy cycles',sp_stall_tp:'Shader stalls on texture',fs_texture:'Fragment texture',fs_full_alu:'Fragment full ALU',fs_half_alu:'Fragment half ALU',ic_l1_requests:'Instruction L1 requests',ic_l1_misses:'Instruction L1 misses',tp_l1_requests:'Texture L1 requests',tp_l1_misses:'Texture L1 misses',uche_tp_beats:'UCHE texture beats'});
let active=Math.max(0,runs.findIndex(r=>r.api==='pixel'&&r.hz===72&&r.step===1));
const svg=$('plot'), slider=$('cursor');
function draw(){
 const r=runs[active],w=Math.max(svg.clientWidth,230),h=224,left=43,end=w-12,base=191;
 const target=1000*r.step/r.hz,lo=Math.floor(Math.min(target,...r.bins.filter(b=>b[0]).map(b=>b[1]))-.3),
       hi=Math.ceil(r.max_ms+.25),step=Math.ceil((hi-lo)/4),
       x=t=>left+(end-left)*t/r.seconds,y=t=>base-(t-lo)/(hi-lo)*170,
       center=i=>(i+Math.min(i+1,r.seconds))/2;
 const line=(a,b,c,d,style='')=>'<line x1="'+a+'" y1="'+b+'" x2="'+c+'" y2="'+d+'" '+style+'/>',
       text=(a,b,value,align)=>'<text x="'+a+'" y="'+b+'" text-anchor="'+align+'">'+value+'</text>';
 svg.setAttribute('viewBox','0 0 '+w+' '+h);
 let start=r.profile.offset,stop=start+r.profile.duration;
 let s='<rect x="'+x(start)+'" y="19" width="'+(x(stop)-x(start))+'" height="172" fill="#385063" opacity=".62"/>';
 s+='<g fill="#bbccdb" font-size="12">'+text(5,13,'ms','start');
 for(let v=lo;v<=hi;v+=step) s+=line(left,y(v),end,y(v),'stroke="#3a4a5b"')+text(left-9,y(v)+4,v,'end');
 for(let t=0;t<=r.seconds;t+=(w<480?15:10))s+=text(x(t),213,t+'s',t>r.seconds-2?'end':'middle');
 s+='</g>'+line(left,y(target),end,y(target),'stroke="#bacad8" stroke-dasharray="5 5"');
 for(let j of [2,1]){
  let path='',pen='M';
  r.bins.forEach((b,i)=>{if(!b[0]){pen='M';return}path+=pen+x(center(i))+','+y(b[j]);pen='L'});
  s+='<path d="'+path+'" stroke="'+(j===1?'#69e0c9':'#c5aeff')+'" fill="none" stroke-linejoin="round" stroke-width="2"/>';
 }
 for(let [t,v] of r.spikes)s+='<path transform="translate('+x(t)+' '+y(v)+')" d="M0 -5L5 0 0 5 -5 0Z" fill="#ff998a"/>';
 let i=+slider.value,b=r.bins[i];
 s+=line(x(center(i)),20,x(center(i)),base,'stroke="#eef7fc" opacity=".64"');
 if(b[0])for(let j of [1,2])s+='<circle cx="'+x(center(i))+'" cy="'+y(b[j])+'" r="3.7" stroke="#0b141c" fill="'+(j===1?'#69e0c9':'#c5aeff')+'"/>';
 svg.innerHTML=s;
 $('readout').textContent=i+'–'+Math.min(i+1,r.seconds)+' s   ·   '+b[0]+' returns'+(b[0]?'   ·   Median '+fmt(b[1])+' ms   ·   P99 '+fmt(b[2])+' ms':'');
}
function choose(i){
 active=i;const r=runs[i];
 triggers.forEach((el,j)=>el.setAttribute('aria-current',i===j?'true':'false'));
 $('picker').value=String(i);
 $('caption').textContent='Stereo capture · '+title(r);
 $('photo').src='data:image/png;base64,'+r.png;
 $('facts').innerHTML= fact('Measured window',fmt(r.seconds)+' s')+fact('Submit returns',num(r.frames))+
 fact('App target',fmt(1000*r.step/r.hz)+' ms')+fact('Stale / early / tear rates',fmt(r.stale_per_s)+' / '+fmt(r.early_per_s)+' / '+fmt(r.tears_per_s))+
 fact('GPU busy · '+r.panel_samples+' samples',between([r.busy[0],r.busy[2]])+'%')+
 fact('Battery · throttle flag',between(r.battery_range_c)+' °C · '+r.max_throttled);
 slider.max=r.bins.length-1;
 slider.value=Math.min(r.bins.length-1, Math.floor(r.spikes.length?r.spikes[0][0]:r.seconds/2));
 draw();
}
$('picker').onchange=e=>choose(+e.target.value);
slider.oninput=draw;
svg.onpointermove=svg.onpointerdown=e=>{
 let t=(e.clientX-svg.getBoundingClientRect().left-43)/(svg.clientWidth-55);
 slider.value=Math.max(0,Math.min(slider.max,Math.floor(t*runs[active].seconds)));draw();
};
$('preview').onclick=()=>{
 $('zoomTitle').textContent=title(runs[active]);
 $('large').src=$('photo').src;
 $('zoom').showModal();
};
$('close').onclick=()=>$('zoom').close();
window.addEventListener('resize',draw);
choose(active);
</script></body></html>"""

if __name__ == "__main__":
    main()
