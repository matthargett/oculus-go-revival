// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
function fakeDevTools() {
  let page=process.argv[2],url=process.env.BASE+'probe.html';
  const tab={url,type:'page',webSocketDebuggerUrl:'ws://127.0.0.1:4567/devtools/page/PAGE'};
  globalThis.fetch=async ()=>({json:()=>[tab]});
  function deliver(sock,body){queueMicrotask(()=>sock.onmessage({data:JSON.stringify(body)}));}
  globalThis.WebSocket=class {
    constructor(){this.readyState=1;queueMicrotask(()=>this.onopen());}
    close(){}
    send(request){
      const {id,method,params}=JSON.parse(request);
      const response={id,result:{}};
      console.log('cdp',method);
      if(method==='Runtime.evaluate'){
        let value;
        const expr=params.expression;
        if(expr==='location.href')value=url;
        if(expr.includes('document.visibilityState==='))value=true;
        if(expr.startsWith('(function inspect'))value={ready:true,hit:true,x:20,y:25};
        if(expr.startsWith('(function snapshot')){
          value={sessions:[{mode:'immersive-vr',status:'rejected'}],activations:1,variant:'bunny'};
        }
        response.result={result:{value}};
      }
      if(method==='Fetch.enable'){
        if(params.patterns[0].urlPattern!==process.env.BASE+page)throw Error('wrong pattern');
      }
      if(method==='Page.navigate'){
        const req={requestId:'response',resourceType:'Document',request:{url:params.url,method:'GET'},
          responseStatusCode:200,responseHeaders:[{name:'Content-Type',value:'text/html'}]};
        deliver(this,{method:'Fetch.requestPaused',params:req});
        this.navigation=id;
        return;
      }
      if(method==='Fetch.getResponseBody')response.result={base64Encoded:true,body:params.requestId==='script'?process.env.MENU:process.env.RAW};
      if(method==='Fetch.fulfillRequest'&&params.requestId==='script'){
        if(params.body!==process.env.WANT_MENU)throw Error('mismatched module');
      }else if(method==='Fetch.fulfillRequest'){
        if(process.env.PACIFIC_MENU_CONTROL==='1'&&process.env.MENU){
          const req={requestId:'script',resourceType:'Script',responseStatusCode:200,
            request:{url:process.env.BASE+'js/render/nodes/menu-system.js',method:'GET'},responseHeaders:[]};
          deliver(this,{method:'Fetch.requestPaused',params:req});
        }
        if(params.body!==process.env.WANT)throw Error('mismatched response');
        url=process.env.BASE+page;
        deliver(this,{id:this.navigation,result:{}});
      }
      if(method==='Fetch.failRequest')deliver(this,{id:this.navigation,result:{errorText:'response rejected'}});
      deliver(this,response);
    }
  };
}
function exercise(drift,menu=''){
  const tmp=fs.mkdtempSync(path.join(os.tmpdir(),'response-test-'));
  try{
    fs.writeFileSync(path.join(tmp,'adb'),`#!/bin/sh
echo "$*" >>"$PATH/calls"
case "$*" in
  "-s PACIFICRAM shell uname -r") echo 4.4.302-pacific ;;
  "-s PACIFICRAM shell cat /proc/uptime") echo "11.0 0.0" ;;
  "-s PACIFICRAM forward tcp:0 localabstract:chrome_devtools_remote") echo 4567 ;;
  "-s PACIFICRAM forward --remove tcp:4567") ;;
  *) exit 1 ;;
esac
`,{mode:0o700});
    const prelude='data:text/javascript,'+encodeURIComponent('('+fakeDevTools.toString()+')()');
    const runner=fileURLToPath(new URL('./cdp.mjs',import.meta.url));
    const read=name=>fs.readFileSync(process.env.SAMPLE_RESPONSES+'/'+name);
    const raw=read('eqrt-video.html');
    if(drift)raw[0]^=1;
    const child=spawnSync(process.execPath,['--import',prelude,runner,'layers-samples/eqrt-video.html'],{
      env:{PATH:tmp,PACIFIC_SOURCE_CONTROL:'1',PACIFIC_MENU_CONTROL:menu?'1':'0',
        MENU:menu==='missing'?'':read('menu-system.js').toString('base64'),
        WANT_MENU:read('after-menu-system.js').toString('base64'),BASE:read('base').toString(),RAW:raw.toString('base64'),WANT:read('after-eqrt-video.html').toString('base64')},
      timeout:5000,encoding:'utf8'});
    assert.equal(child.stderr,'');
    assert.match(fs.readFileSync(path.join(tmp,'calls'),'utf8'),/forward --remove tcp:4567\n$/);
    return child;
  }finally{
    fs.rmSync(tmp,{recursive:true,force:true});
  }
}
test('CDP dispatches correct labelled response',()=>{
  const {status,stdout}=exercise(false);
  assert.equal(status,0,stdout);
  assert.match(stdout,/cdp Fetch.fulfillRequest/);
  assert.match(stdout,/control-only layers-samples\/eqrt-video.html .*"variant":"corrected-source-bunny"/);
  assert.match(stdout,/cdp Fetch.disable/);
  assert.match(stdout,/permissions reset/);
});
test('CDP refuses tampered bytes without a click or result',()=>{
  const {status,stdout}=exercise(true);
  assert.equal(status,1);
  assert.match(stdout,/correction-rejected/);
  assert.match(stdout,/cdp Fetch.failRequest/);
  assert.match(stdout,/permissions reset/);
  assert.doesNotMatch(stdout,/cdp Input|cdp Fetch.fulfillRequest| result /);
});
test('menu run requires a second verified response before activation',()=>{
  const good=exercise(false,'verified');
  assert.equal(good.status,0,good.stdout);
  assert.match(good.stdout,/control-only .*corrected-source-menu-bunny/);
  const missing=exercise(false,'missing');
  assert.equal(missing.status,1);
  assert.match(missing.stdout,/Missing menu module correction proof/);
  assert.doesNotMatch(missing.stdout,/cdp Input| control-only /);
});
