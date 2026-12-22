// SPDX-License-Identifier: BSD-3-Clause
// Compare only foreground pixels, without averaging in black background.
import {readFileSync} from 'node:fs';
import {join} from 'node:path';
import {createHash} from 'node:crypto';
import {pathToFileURL} from 'node:url';
import {quality} from './quality.mjs';

export function readCapture(folder){
  const load=name=>readFileSync(join(folder,name));
  const m=JSON.parse(load('capture.json'));
  const same=(a,b)=>JSON.stringify(a)===JSON.stringify(b);
  if(!same(m.crop,[192,672,640,384])||!same(m.times,[0,1.25,3.5])||
     !same(m.target,[1280,1440,2])||m.format!=='rgba8unorm'||m.frames<24||
     !same(m.quality,quality(m.quality.grid,m.quality.iterations,m.quality.geometry))||m.images.length!==6)
    throw Error('Unexpected capture format');
  const pixels=m.images.map(({name,sha256},i)=>{
    if(name!=='phase'+(i>>1)+'-eye'+(i&1)+'.rgba')throw Error('Unexpected image name');
    const bytes=load(name);
    if(bytes.length!==m.crop[2]*m.crop[3]*4||
       sha256!==createHash('sha256').update(bytes).digest('hex'))throw Error('Corrupt frame '+name);
    return bytes;
  });
  for(let i=0;i<6;i+=2){
    if(i&&pixels[i].equals(pixels[i-2]))throw Error('Static capture across animation phases');
  }
  return {m,pixels};
}

// The sample's opaque FPS panel projects to the bottom center of the
// benchmark crop. Its green digits and moving bar are not part of the knot.
// Keep every pixel on either side, including the bottom of the rotated mesh.
const fpsPanel={x:411,y:330,width:74,height:54};
function mask(pixels,channel,w,h,skip){
  const inside=new Uint8Array(w*h),edges=[];
  for(let i=0;i<inside.length;++i){
    if(skip&&i>=skip.y*w&&i<(skip.y+skip.height)*w&&
       i%w>=skip.x&&i%w<skip.x+skip.width)continue;
    const pos=i*4;
    inside[i]=Number(pixels[pos+channel]-Math.max(pixels[pos+1-channel],pixels[pos+2])>=12);
  }
  for(let i=0;i<inside.length;++i)if(inside[i]){
    const x=i%w,y=Math.floor(i/w);
    if(x===0||x===w-1||y===0||y===h-1)throw Error('Object touches the crop boundary');
    if(!inside[i+1]||!inside[i-1]||!inside[i+w]||!inside[i-w])edges.push([x,y]);
  }
  if(!edges.length)throw Error('No visible shape');
  return {inside,edges};
}
function distance(from,to){
  return from.map(([x,y])=>{
    let best=Infinity;
    for(const [u,v] of to){
      const d=(x-u)**2+(y-v)**2;
      if(d<best)best=d;
      if(best===0)break;
    }
    return Math.sqrt(best);
  });
}
const round=x=>Math.round(x*10000)/10000;

export function compareShape(a,b,w,h,channel,skip){
  const A=mask(a,channel,w,h,skip),B=mask(b,channel,w,h,skip);
  let common=0,area=0,squared=0,absolute=0;
  for(let i=0;i<w*h;++i){
    if(!A.inside[i]&&!B.inside[i])continue;
    common+=A.inside[i]&B.inside[i];
    area++;
    for(let k=0;k<3;k++){
      const delta=b[4*i+k]-a[4*i+k];
      squared+=delta*delta;
      absolute+=Math.abs(delta);
    }
  }
  const edges=[...distance(A.edges,B.edges),...distance(B.edges,A.edges)].sort((x,y)=>x-y);
  return {unionPixels:area,iou:round(common/area),mae:round(absolute/(3*area)),
    rmse:round(Math.sqrt(squared/(3*area))),edgeP95:round(edges[Math.ceil(.95*edges.length)-1]),
    edgeMax:round(edges.at(-1))};
}

export function compare(reference,candidate){
  const a=readCapture(reference),b=readCapture(candidate);
  if(a.m.quality.geometry||a.m.samples===1||a.m.quality.grid!==100||a.m.quality.iterations!==6||
     a.m.proof.base!==b.m.proof.base||a.m.proof.original!==b.m.proof.original)
    throw Error('Use an unscaled six-iteration reference and the same base patch');
  const [, ,w,h]=a.m.crop;
  const details=[],eyePairs=[];
  for(let i=0;i<6;i++){
    if(!(i&1))eyePairs.push({phase:i>>1,referenceEqual:a.pixels[i].equals(a.pixels[i+1]),
      candidateEqual:b.pixels[i].equals(b.pixels[i+1])});
    for(const channel of [0,1]){
      const stats=compareShape(a.pixels[i],b.pixels[i],w,h,channel,fpsPanel);
      if(stats.unionPixels<1000)throw Error('Insufficient target geometry');
      details.push({phase:i>>1,eye:i&1,shape:a.m.quality.meshes[channel].name,...stats});
    }
  }
  const worst={};
  for(const key of ['iou','mae','rmse','edgeP95','edgeMax'])
    worst[key]=(key==='iou'?Math.min:Math.max)(...details.map(d=>d[key]));
  return {reference:a.m.quality,candidate:b.m.quality,samples:[a.m.samples??4,b.m.samples??4],fpsPanel,worst,eyePairs,details};
}

if(process.argv[1]&&import.meta.url===pathToFileURL(process.argv[1]).href){
  const [a,b]=process.argv.slice(2);
  if(!a||!b)throw Error('Supply the unscaled and candidate capture directories');
  console.log(JSON.stringify(compare(a,b),null,2));
}
