// SPDX-License-Identifier: BSD-3-Clause
// Read the actual responses. This mode never intercepts or fulfills requests.
import {createHash} from 'node:crypto';
import {readFileSync} from 'node:fs';
const lock=JSON.parse(readFileSync(new URL('./fork-lock.json',import.meta.url)));

export function observeFork(root,assets,call){
  const urls=new Map(assets.map(key=>[root+key+(key.endsWith('.html')?'?packed=1':''),key]));
  const pending=new Map(), verified=new Map();
  let failed;
  async function check(key,requestId){
    const {body,base64Encoded}=await call('Network.getResponseBody',{requestId},10000);
    // Undo only the local import URLs in our private copy for hashing.
    const text=Buffer.from(body,base64Encoded?'base64':'utf8').toString('utf8');
    const original=text
      .replaceAll(root+'deps/motion.js','https://cdn.jsdelivr.net/npm/@webxr-input-profiles/motion-controllers@1.0/dist/motion-controllers.module.js')
      .replaceAll(root+'deps/profiles','https://cdn.jsdelivr.net/npm/@webxr-input-profiles/assets@1.0/dist/profiles');
    if(createHash('sha256').update(original).digest('hex')!==lock.files[key])
      throw Error('Unexpected fork response '+key);
    verified.set(key,lock.files[key]);
  }
  function event(method,params){
    if(method==='Network.responseReceived'){
      const key=urls.get(params.response.url);
      if(!key)return;
      if(params.response.status!==200||params.type!==(key.endsWith('.js')?'Script':'Document'))
        failed=Error('Unexpected response '+key+' '+params.response.status+' '+params.type);
      else pending.set(params.requestId,key);
    }else if(method==='Network.loadingFinished'&&pending.has(params.requestId)){
      const key=pending.get(params.requestId);
      pending.delete(params.requestId);
      check(key,params.requestId).catch(e=>{failed=e;});
    }
  }
  async function proof(wait,budget){
    for(let i=0;i<80&&!failed&&verified.size<urls.size;i++){budget();await wait(100);}
    if(failed)throw failed;
    if(verified.size!==urls.size)throw Error('Missing fork responses '+assets.filter(key=>!verified.has(key)));
    return {commit:lock.commit,files:Object.fromEntries(verified)};
  }
  return {event,proof};
}
