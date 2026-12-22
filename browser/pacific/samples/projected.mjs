// SPDX-License-Identifier: BSD-3-Clause
// Host-only geometric check. Use the pinned WebXR sample's mesh builders,
// original ripple and benchmark matrices. This predicts geometric coverage,
// not browser shader color, GPU sample locations or through-lens quality.
import {readFileSync as read} from 'node:fs';
import {resolve} from 'node:path';
import {execFileSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import {runInNewContext as vm} from 'node:vm';
import {configureQuality} from './quality.mjs';
import {setup} from './lod.mjs';
import {spec} from './controls.mjs';
import {configureCull} from './cull.mjs';

const p='webgpu/input-selection-benchmark.html';
const archive=resolve(process.argv[2]||'build/samples.zip');
const pin=read(new URL('./sources.lock',import.meta.url),'utf8').split('\n')
  .find(line=>line.split(' ')[1]==='samples.zip').split(' ');
const prefix='webxr-samples-'+pin[2].split('/').at(-1)+'/';
const sha=data=>createHash('sha256').update(data).digest('hex');
if(sha(read(archive))!==pin[0])throw Error('Use the unmodified samples.zip from sources.lock');
const fixture=name=>execFileSync('unzip',['-p',archive,prefix+name],{encoding:'utf8'});
const stream=fixture('js/render/geometry/primitive-stream.js')
  .split('export class PrimitiveStream')[1].split('export class GeometryBuilderBase')[0];
const input=fixture(p);

function geometry(percent,balanced){
  const run=setup(spec(p),'lod-benchmark','#xr-button','1','bundle','original','two');
  configureQuality(run,percent,'6','combined',balanced?'balanced':undefined);
  if(balanced)configureCull(run);
  if(sha(input)!==run.catalog[p].before)throw Error('Unexpected sample');
  const html=run.catalog[p].quality(input);
  const create=html.slice(html.indexOf('function normalizeVector'),html.indexOf('function createSelectionScene'));
  const bodies=vm('class PrimitiveStream'+stream+'\n'+create+'\n[createRuffledSpherePrimitive({}),createTorusKnotPrimitive({})]',
      {vec3:{fromValues:(...x)=>x},createRipplePrimitive:(r,s)=>s});
  return bodies.map((s,i)=>{
    const shape=run.quality.meshes[i];
    if(s._indices.length!==shape.triangles*3||s._vertices.length!==shape.vertices*8)
      throw Error('Mesh count mismatch');
    return {id:i,V:new Float32Array(s._vertices),I:new Uint16Array(s._indices),...shape};
  });
}

// Crops keep the native fractional center. Test one center sample and four
// rotated-grid samples per pixel, Y increasing upward in clip space.
const W=256,H=320;
const px=[.5,.375,.875,.125,.625],py=[.5,.875,.625,.375,.125];
function raster({id,V,I},t){
  const sx=Math.sin(t/2.5),cx=Math.cos(t/2.5),sy=Math.sin(t/3.75),cy=Math.cos(t/3.75);
  const POS=new Float32Array(V.length/8*3),phase=id*1.37;
  const xOff=640*(1+(id===0?-1.1:0)/2.6),yOff=720*(1+(1.45-1.85)/1.9);
  for(let i=0,j=0;i<V.length;i+=8,j+=3){
    const a=V[i],b=V[i+1],c=V[i+2];
    const wave=(11.7*a+7.9*b+5.3*c)*7+t*7.5+phase;
    const amp=(Math.sin(wave)+0.45*Math.sin(wave*1.73+b*13))*0.04/Math.hypot(V[i+5],V[i+6],V[i+7]);
    const x=a+V[i+5]*amp,y=b+V[i+6]*amp,z=c+V[i+7]*amp;
    const dx=cy*x+sy*z,dz=-sy*x+cy*z;
    POS[j]=W/2+xOff-Math.floor(xOff)+dx*(640/2.6);
    POS[j+1]=H/2+yOff-Math.floor(yOff)+(cx*y-sx*dz)*(720/1.9);
    POS[j+2]=sx*y+cx*dz;
  }
  // Greater world Z is closer to the fixed camera. Keep the closest depth
  // of each winding independently for a two-sided versus culled comparison.
  const front=new Float32Array(W*H*5).fill(-10),back=new Float32Array(W*H*5).fill(-10);
  let positive=0,negative=0;
  for(let q=0;q<I.length;q+=3){
    const a=I[q]*3,b=I[q+1]*3,c=I[q+2]*3;
    const ax=POS[a],ay=POS[a+1],az=POS[a+2];
    const bx=POS[b],by=POS[b+1],bz=POS[b+2];
    const cx=POS[c],cy=POS[c+1],cz=POS[c+2];
    const area=(bx-ax)*(cy-ay)-(by-ay)*(cx-ax);
    if(!area)continue;
    if(area>0)positive++;else negative++;
    const xa=Math.floor(Math.min(ax,bx,cx)),xb=Math.floor(Math.max(ax,bx,cx)),
          ya=Math.floor(Math.min(ay,by,cy)),yb=Math.floor(Math.max(ay,by,cy));
    if(xa<0||ya<0||xb>=W||yb>=H)throw Error('off crop');
    const d=area>0?front:back;
    for(let y=ya;y<=yb;y++)for(let x=xa;x<=xb;x++)for(let k=0;k<5;k++){
      const X=x+px[k]-ax,Y=y+py[k]-ay;
      const u=(X*(cy-ay)-Y*(cx-ax))/area,v=(Y*(bx-ax)-X*(by-ay))/area;
      if(u<0||v<0||u+v>1)continue;
      const at=(y*W+x)*5+k;
      d[at]=Math.max(d[at],az+u*(bz-az)+v*(cz-az));
    }
  }
  let active=0,worse=0,gaps=0,depth=0,center=0,centerWorse=0;
  const coverage=new Uint8Array(W*H),single=new Uint8Array(W*H);
  for(let i=0;i<front.length;i++){
    if(front[i]<-1&&back[i]<-1)continue;
    const j=(i/5)|0;
    if(i%5===0){
      single[j]=4;
      center++;
      if(back[i]>front[i]+1e-6)centerWorse++;
    }else{
      coverage[j]++;
      active++;
      if(back[i]>front[i]+1e-6){
        worse++;
        if(front[i]<-1)gaps++;else depth=Math.max(depth,back[i]-front[i]);
      }
    }
  }
  return {t,positive,negative,active,worse,gaps,depth,center,centerWorse,coverage,single};
}
const runs=42;
const requested=process.argv.slice(3);
const grids=requested.length?requested:['25','35','39','40','41','42','43','45','48','50','70'];
const baseline=[];
for(const [grid,balanced] of [['100',false],['70',false],...grids.map(g=>[g,true])]){
  for(const mesh of geometry(grid,balanced)){
    const frames=[];
    for(let j=0;j<runs;j++){
      const t=[0,1.25,3.5][j]??(j-2)*Math.SQRT2/3;
      const {coverage,single,...s}=raster(mesh,t);
      const ref=baseline[mesh.id*runs+j]??=coverage;
      let area=0,disagree4=0,disagree1=0;
      for(let i=0;i<ref.length;i++){
        area+=ref[i];
        disagree4+=Math.abs(coverage[i]-ref[i]);
        disagree1+=Math.abs(single[i]-ref[i]);
      }
      frames.push({...s,disagree4,disagree1,area});
    }
    const totals={};
    for(const key of Object.keys(frames[0]))totals[key]=frames.reduce((sum,f)=>sum+f[key],0);
    const summary={grid,balanced,shape:mesh.name,columns:mesh.columns,rows:mesh.rows,
      triangles:mesh.triangles,frames:runs,
      worstPhase4Pct:Math.max(...frames.map(f=>100*f.disagree4/f.area)),
      worstPhase1Pct:Math.max(...frames.map(f=>100*f.disagree1/f.area)),
      backPct:100*totals.negative/(totals.positive+totals.negative),
      centerChangePct:100*totals.centerWorse/totals.center,
      msaaChangePct:100*totals.worse/totals.active,
      gaps:totals.gaps,msaaChanged:totals.worse,msaaSamples:totals.active,
      maxDepthDiffMm:1000*Math.max(...frames.map(f=>f.depth)),
      maskError1Pct:100*totals.disagree1/totals.area,
      maskError4Pct:100*totals.disagree4/totals.area};
    console.log(JSON.stringify(summary));
    if(balanced&&mesh.id===0&&(totals.worse||totals.centerWorse))
      throw Error('Culling would change nearest sphere depth');
  }
}
