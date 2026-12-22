// SPDX-License-Identifier: BSD-3-Clause
const {test}=require('node:test');
const assert=require('node:assert/strict');
const {readFileSync}=require('node:fs');
const vm=require('node:vm');
const source=readFileSync(__dirname+'/original-frames.js','utf8');

function packet(type,size,pts){
  const data=Buffer.alloc(16+size);
  data.writeUInt32LE(type);data.writeUInt32LE(size,4);data.writeBigInt64LE(BigInt(pts),8);
  return data;
}
async function run(movie,nativePCM,records){
  const events=[],url='http://127.0.0.1:37919/id/everest.mp4';
  const option={value:url,dataset:{}};
  const calls=[];
  class Media extends EventTarget{
    set src(value){this.other=value;}
    get src(){return this.other;}
  }
  class Video extends Media{}
  class Track{
    constructor(info){
      this.kind=info.kind;
      this.writable=new WritableStream({write:frame=>events.push([info.kind,frame.info])});
    }
    readyState='live';
    stop(){}
  }
  class Frame{constructor(data,info){this.info=info||data;}close(){}}
  const ctx={HTMLMediaElement:Media,HTMLVideoElement:Video,TextDecoder,
    MediaStreamTrackGenerator:Track,MediaStream:class{},VideoFrame:Frame,AudioData:Frame,
    URL,AbortController,setTimeout,performance,console:{error(){}},addEventListener(){},
    location:{href:'http://127.0.0.1:37919/id/webgpu/media-layer-sample.html'},
    document:{querySelector:()=>({selectedOptions:[option]})},
    fetch:async (path,opts)=>{
      calls.push([path,opts.redirect]);
      return new Response(new ReadableStream({start(c){
        const bytes=Buffer.concat(records);
        // Split a header and put two or more records in one network chunk.
        c.enqueue(bytes.subarray(0,3));c.enqueue(bytes.subarray(3));c.close();
      }}));
    }};
  ctx.self=ctx;
  vm.runInNewContext('('+source+'\n)',ctx)({movie,nativePCM});
  const v=new Video();
  v.src='https://example.invalid/everest.mp4';
  assert.equal(v.other,'https://example.invalid/everest.mp4');
  assert.equal(calls.length,0);
  v.src=url;
  for(let i=0;i<100&&!ctx.__xrOriginal?.eof&&!ctx.__xrOriginal?.error;i++)
    await new Promise(resolve=>setTimeout(resolve,5));
  ctx.__xrOriginalStop();
  return {events,calls,option,stats:ctx.__xrOriginal};
}

test('stereo preserves both eyes and forwards audio exactly once',async()=>{
  const r=await run('default',false,[packet(1,4096,0),packet(2,1440*1440*3/2,0)]);
  assert.equal(r.stats.samples,1024);
  assert.equal(r.stats.eof,true);
  assert.deepEqual(r.events.map(x=>x[0]),['audio','video']);
  assert.equal(r.events[1][1].visibleRect,undefined);
  assert.deepEqual(r.calls,[['http://127.0.0.1:37919/id/decoded/everest.frames','error']]);
});

test('mono selects one eye and native PCM avoids double playback',async()=>{
  const r=await run('mono',true,[packet(1,4096,0),packet(2,1536*768*3/2,1)]);
  assert.equal(r.stats.samples,1024);
  assert.deepEqual(r.events.map(x=>x[0]),['audio','video']);
  assert.equal(r.events[1][1].visibleRect.width,768);
  assert.equal(r.option.dataset.layout,'mono');
  assert.equal(r.option.dataset.angle,'180');
  assert.equal(r.stats.audio,'native-requested');
});

test('invalid and truncated records terminate the stream',async()=>{
  for(const rec of [packet(2,30,0),packet(1,5,0),packet(1,4,0).subarray(0,16)]){
    const r=await run('sloths',true,[rec]);
    assert.match(r.stats.error,/Bad frame|Truncated/);
    assert.equal(r.events.length,0);
  }
});
