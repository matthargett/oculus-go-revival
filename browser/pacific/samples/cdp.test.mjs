// SPDX-License-Identifier: BSD-3-Clause
// Exercise the host driver in a child with a private PATH, fake adb and
// in-memory CDP endpoint. No permissions or real sockets are involved.
import {test} from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';

function fakeDevTools() {
  const control=process.env.CASE==='control';
  const teardown=process.env.CASE.startsWith('exit-');
  let polls=0;
  // Shorten just the CDP deadlines. A simulated 7 s reply misses the
  // default 4.8 s limit but should fit a bounded XR transition.
  const timer=globalThis.setTimeout;
  if(teardown)globalThis.setTimeout=(fn,ms)=>timer(fn,ms/100);
  const page=process.env.CASE==='prism'?'webgpu/vr-barebones.html':process.env.CASE==='repeat'?'webgpu/input-selection-benchmark.html':control?'layers-samples/destroy-layer.html':'vr-barebones.html';
  let url='http://127.0.0.1:37919/ab56ab56-ab56-4744-ab56-ab56a926abc0/'+page;
  const tab={url,type:'page',webSocketDebuggerUrl:'ws://127.0.0.1:4567/devtools/page/PAGE'};
  const stale={...tab,url:url.replace('ab56ab56','12345678')};
  globalThis.fetch=async ()=>({json:()=>process.env.CASE==='multiple'?[tab,tab]:
    process.env.CASE==='stale'?[stale,tab]:[tab]});
  globalThis.WebSocket=class {
    static OPEN=1;
    readyState=1;
    constructor(){queueMicrotask(()=>this.onopen());}
    close(){}
    send(request){
      const {id,method,params}=JSON.parse(request);
      const response={id,result:{}};
      let delayed=false;
      console.log('cdp',method,method==='Browser.grantPermissions'?JSON.stringify(params):'');
      if(method==='Page.navigate'){
        url=params.url;
        if(process.env.CASE==='prism'&&url.endsWith('/webgpu/vr-barebones.html'))
          queueMicrotask(()=>this.onmessage({data:JSON.stringify({
            method:'Fetch.requestPaused',params:{request:{url,method:'GET'},resourceType:'Document',
              requestId:'prism',responseStatusCode:200,responseHeaders:[]}})}));
        console.log('navigate',new URL(url).pathname.split('/').slice(2).join('/'));
      }
      if(method==='Page.addScriptToEvaluateOnNewDocument')response.result.identifier='injection';
      if(method==='Fetch.getResponseBody')response.result={body:'untrusted barebones'};
      if(method==='Runtime.evaluate'){
        let value;
        const expr=params.expression;
        if(expr==='location.href')value=url;
        if(expr.includes('counts: self.__pacificDestroy'))value={counts:{}};
        if(expr.includes('document.visibilityState==='))value=true;
        if(expr.startsWith('(function inspect'))value={ready:true,hit:true,x:20,y:25};
        if(expr.startsWith('(function snapshot')){
          value={sessions:[{mode:'immersive-vr',status:'rejected'}],activations:1};
        }
        if(teardown&&expr.startsWith('(function snapshot')){
          value={sessions:[{mode:'immersive-vr',status:'started',stereo:30,completed:30}],activations:1};
        }
        if(teardown&&expr.startsWith('(async function endSession')){
          console.log('end-request');
          if(process.env.CASE==='exit-stuck')return;
          delayed=true;
        }
        if(teardown&&expr.includes('ended:!window.__xrSession')){
          ++polls;
          value={url:process.env.CASE==='exit-away'?'https://example.com/':url,
            ended:polls>=2,visible:polls>=3};
        }
        response.result={result:{value}};
      }
      if(method==='Page.navigate'&&process.env.CASE==='abort')response.error={message:'navigation failed'};
      const reply=()=>this.onmessage({data:JSON.stringify(response)});
      if(delayed||method==='Page.navigate'&&process.env.CASE==='exit-slow')timer(reply,70);
      else queueMicrotask(reply);
    }
  };
}

function exercise(scenario){
  const tmp=fs.mkdtempSync(path.join(os.tmpdir(),'sample-test-'));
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
    const control=scenario==='control';
    const page=scenario==='prism'?'webgpu/vr-barebones.html':scenario==='repeat'?'webgpu/input-selection-benchmark.html':control?'layers-samples/destroy-layer.html':'vr-barebones.html';
    const pages=scenario==='exit-slow'?[page,'webgpu/vr-barebones.html']:[page];
    const child=spawnSync(process.execPath,['--import',prelude,runner,...pages],{
      env:{PATH:tmp,CASE:scenario,PACIFIC_PRISM:scenario==='prism'?'1280':'',
        PACIFIC_XR_SETTLE:scenario.startsWith('exit-')&&scenario!=='exit-default'?'1':'0',
        CURRENT_SAMPLE_ROOT:scenario==='stale'?'http://127.0.0.1:37919/ab56ab56-ab56-4744-ab56-ab56a926abc0/':'',
        PACIFIC_DESTROY_CONTROL:control?'1':'0'},timeout:5000,encoding:'utf8'});
    assert.equal(child.stderr,'');
    assert.match(fs.readFileSync(path.join(tmp,'calls'),'utf8'),/forward --remove tcp:4567\n$/);
    return child;
  }finally{
    fs.rmSync(tmp,{recursive:true,force:true});
  }
}

test('scope VR to loopback, drive a rejected request and release the grant',()=>{
  const {status,stdout}=exercise('normal');
  assert.equal(status,0,stdout);
  assert.ok(stdout.includes('cdp Browser.grantPermissions {"permissions":["vr"],"origin":"http://127.0.0.1:37919"}'));
  assert.equal(stdout.match(/cdp Input.dispatchMouseEvent/g).length,2);
  assert.match(stdout,/result vr-barebones.html .*"status":"rejected"/);
  assert.match(stdout,/permissions reset/);
});
test('reset the grant even after navigation fails',()=>{
  const {status,stdout}=exercise('abort');
  assert.equal(status,1);
  assert.match(stdout,/navigation failed/);
  assert.match(stdout,/permissions reset/);
  assert.doesNotMatch(stdout,/cdp Input/);
});
test('fail before grant if multiple tabs match',()=>{
  const {status,stdout}=exercise('multiple');
  assert.equal(status,1);
  assert.match(stdout,/More than one matching sample tab/);
  assert.doesNotMatch(stdout,/cdp Browser/);
});

test('projection control is opt-in and never attached to other pages',()=>{
  const runner=fileURLToPath(new URL('./cdp.mjs',import.meta.url));
  const child=spawnSync(process.execPath,[runner,'webgpu/vr-barebones.html'],{
    env:{PATH:'',COMPAT:'projection'},timeout:5000,encoding:'utf8'});
  assert.notEqual(child.status,0);
  assert.match(child.stderr,/Only the four WebGPU geometric pages/);
});

test('destroy control is labelled, excluded from results and unregistered',()=>{
  const {status,stdout}=exercise('control');
  assert.equal(status,0,stdout);
  assert.match(stdout,/control-only layers-samples\/destroy-layer.html .*quad-destroy-control/);
  assert.doesNotMatch(stdout,/ result /);
  assert.match(stdout,/cdp Page.removeScriptToEvaluateOnNewDocument/);
  assert.match(stdout,/permissions reset/);
});

test('keep projection and destruction controls separate before opening ADB',()=>{
  const runner=fileURLToPath(new URL('./cdp.mjs',import.meta.url));
  const child=spawnSync(process.execPath,[runner,'layers-samples/destroy-layer.html'],{
    env:{PATH:'',COMPAT:'projection',PACIFIC_DESTROY_CONTROL:'1'},timeout:5000,encoding:'utf8'});
  assert.notEqual(child.status,0);
  assert.match(child.stderr,/Choose one compatibility control/);
});

test('repeated benchmark leaves the old document before re-entering',()=>{
  const {status,stdout}=exercise('repeat');
  assert.equal(status,0,stdout);
  assert.deepEqual(stdout.split('\n').filter(line=>line.startsWith('navigate ')),[
    'navigate vr-barebones.html','navigate webgpu/input-selection-benchmark.html'
  ]);
  assert.equal(stdout.match(/cdp Input.dispatchMouseEvent/g).length,2);
  assert.match(stdout,/permissions reset/);
});

test('select the exact fixture root when Chrome restores an old tab',()=>{
  const {status,stdout}=exercise('stale');
  assert.equal(status,0,stdout);
  assert.match(stdout,/result vr-barebones.html/);
  assert.match(stdout,/permissions reset/);
});

test('allow slow XR exit once, wait for end and visibility before the second page',()=>{
  const {status,stdout}=exercise('exit-slow');
  assert.equal(status,0,stdout);
  assert.equal(stdout.match(/end-request/g).length,2);
  assert.equal(stdout.match(/^navigate /gm).length,2);
  assert.match(stdout,/xr-exit vr-barebones.html .*visibleMs.*\n[\s\S]*navigate webgpu\/vr-barebones.html/);
  assert.match(stdout,/cdp Page.bringToFront/);
  assert.match(stdout,/permissions reset/);
});

test('preserve the default timeout and fail closed on a stalled or replaced XR page',()=>{
  for(const scenario of ['exit-default','exit-stuck','exit-away']){
    const {status,stdout}=exercise(scenario);
    assert.equal(status,1,stdout);
    assert.equal(stdout.match(/end-request/g).length,1);
    assert.match(stdout,scenario==='exit-away'?/Unexpected sample URL/:/timeout Runtime.evaluate/);
    assert.match(stdout,/permissions reset/);
    assert.doesNotMatch(stdout,/xr-exit/);
  }
});

test('Prism intercept rejects a changed host page and restores permission',()=>{
  const {status,stdout}=exercise('prism');
  assert.equal(status,1);
  assert.match(stdout,/Unknown barebones sample/);
  assert.match(stdout,/cdp Fetch.failRequest/);
  assert.match(stdout,/cdp Fetch.disable/);
  assert.match(stdout,/permissions reset/);
});
