// SPDX-License-Identifier: BSD-3-Clause
// Run during the first benchmark load. Collect only the temporary guest.
import {execFileSync} from 'node:child_process';
import {setTimeout as wait} from 'node:timers/promises';
import fs from 'node:fs';

const adb=(...args)=>execFileSync('adb',['-s','PACIFICRAM',...args],{encoding:'utf8',timeout:4000}).trim();
if(adb('shell','uname -r')!=='4.4.302-pacific')throw Error('No Pacific RAM guest');
const file=fs.openSync(process.argv[2],'wx',0o600);
const port=adb('forward','tcp:0','localabstract:chrome_devtools_remote');
let ws,started=false;
try {
  const info=await (await fetch('http://127.0.0.1:'+port+'/json/version',
    {signal:AbortSignal.timeout(2500),redirect:'error'})).json();
  const path=info.webSocketDebuggerUrl ? new URL(info.webSocketDebuggerUrl).pathname : '/devtools/browser';
  if(!path.startsWith('/devtools/browser'))throw Error('Unexpected endpoint');
  ws=new WebSocket('ws://127.0.0.1:'+port+path);
  let complete=false,count=0,error;
  ws.onmessage=({data})=>{
    const m=JSON.parse(data);
    if(m.error)error=m.error.message;
    if(m.id===1&&!m.error)started=true;
    if(m.method==='Tracing.dataCollected'){
      for(const event of m.params.value){
        fs.writeSync(file,JSON.stringify(event)+'\n');
        count++;
      }
    }
    if(m.method==='Tracing.tracingComplete'){
      complete=true;
      if(m.params.dataLossOccurred)error='Lost trace data';
    }
  };
  await new Promise((resolve,reject)=>{
    ws.onopen=resolve;
    ws.onerror=()=>reject(Error('Browser connection failed'));
    setTimeout(()=>reject(Error('Browser timeout')),2500).unref();
  });
  console.log(info.Browser,'uptime',adb('shell','cat /proc/uptime'));
  ws.send(JSON.stringify({id:1,method:'Tracing.start',params:{
    categories:'-*,xr,gpu,viz,disabled-by-default-gpu.service',
    options:'record-continuously',transferMode:'ReportEvents'
  }}));
  await wait(5500);
  if(!started)throw Error(error||'Could not start trace');
  ws.send(JSON.stringify({id:2,method:'Tracing.end'}));
  for(let i=0;i<125&&!complete&&!error;i++)await wait(80);
  if(!complete||error||!count)throw Error(error||'Incomplete trace');
  console.log(count,'events');
} finally {
  ws?.close();
  fs.closeSync(file);
  adb('forward','--remove','tcp:'+port);
}
