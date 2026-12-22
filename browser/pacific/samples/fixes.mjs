// SPDX-License-Identifier: BSD-3-Clause
// Opt-in source changes. Reject any reply except the exact pinned document.
import fs from 'node:fs';
import {createHash} from 'node:crypto';
const fixes=JSON.parse(fs.readFileSync(new URL('./fixes.json',import.meta.url),'utf8'));
export const pages=new Set(Object.keys(fixes));
const digest=bytes=>createHash('sha256').update(bytes).digest('hex');
const video='layers-samples/eqrt-video.html';
export const menu='js/render/nodes/menu-system.js';
function substitutions(root){
  return [
    ['https://d25a56pc18k0co.cloudfront.net/sloths_binaural_3840_180_3D-injected.mp4',root+'media/video/bbb-sunflower-540p2-1min.webm'],
    ['data-video-width=3840 data-video-height=1920 data-video-layout="stereo-left-right"',
     'data-video-width=960 data-video-height=1080 data-video-layout="stereo-top-bottom"'],
    ['stereo-left-right 180 3840x1920 30fps','SUBSTITUTE Big Buck Bunny stereo top/bottom 960x1080'],
    ['<summary>','<summary>[SUBSTITUTE Big Buck Bunny] '],
  ];
}
function edit(text,changes){
  for(const [a,b] of changes){
    if(text.split(a).length!==2)throw Error('Non-unique correction');
    text=text.replace(a,()=>b);
  }
  return text;
}
export function correction(page,root,bytes,catalog=fixes){
  if(!Object.hasOwn(catalog,page)||!/^http:\/\/127\.0\.0\.1:37919\/[a-f0-9-]{36}\/$/.test(root))throw Error('Unknown correction');
  const fix=catalog[page];
  // Undo the sample server's two local imports before hashing, then
  // restore them after editing so the browser never requests the CDN.
  const changes=page===video?substitutions(root):page==='webgpu/input-selection-benchmark.html'?[
    ['https://cdn.jsdelivr.net/npm/@webxr-input-profiles/motion-controllers@1.0/dist/motion-controllers.module.js',root+'deps/motion.js'],
    ['https://cdn.jsdelivr.net/npm/@webxr-input-profiles/assets@1.0/dist/profiles',root+'deps/profiles'],
  ]:[];
  const text=bytes.toString('utf8');
  if(!Buffer.from(text).equals(bytes))throw Error('Page was not UTF-8');
  const original=edit(text,changes.map(([a,b])=>[b,a]));
  if(digest(original)!==fix.before||edit(original,changes)!==text)throw Error('Unverified document bytes');
  const patched=edit(original,fix.edits);
  if(digest(patched)!==fix.after)throw Error('Unverified correction bytes');
  const adjusted=fix.quality?fix.quality(patched):patched;
  const body=Buffer.from(edit(adjusted,changes));
  return {body,proof:{original:fix.before,corrected:digest(adjusted),...(fix.quality?{base:fix.after}:{}),received:digest(bytes),served:digest(body)}};
}
export async function intercept(call,params,page,root,catalog=fixes){
  const {requestId,request,responseStatusCode,responseHeaders,resourceType}=params;
  if(!Object.hasOwn(catalog,page)||request.method!=='GET'||resourceType!==(page.endsWith('.js')?'Script':'Document')||
     request.url!==root+page||responseStatusCode!==200)throw Error('Unexpected document response');
  const {body,base64Encoded}=await call('Fetch.getResponseBody',{requestId});
  const result=correction(page,root,Buffer.from(body,base64Encoded?'base64':'utf8'),catalog);
  const headers=responseHeaders.filter(h=>!(/^(content-length|transfer-encoding|content-encoding)$/i.test(h.name)));
  headers.push({name:'Content-Length',value:String(result.body.length)});
  await call('Fetch.fulfillRequest',{requestId,responseCode:200,responseHeaders:headers,body:result.body.toString('base64')});
  return result.proof;
}
