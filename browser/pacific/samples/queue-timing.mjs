// SPDX-License-Identifier: BSD-3-Clause
// Record the existing RAF and queue calls. No extra promises or GPU queries
// during measurement. Materialize the rows only when the host reads them.
export function timing(){
  const stride=7,storage=new Float64Array(1024*stride);
  storage.fill(NaN);
  let last,request=NaN,frame=0,offset=-1,attempts=0,invalid=0;
  return {
    request(time){request=time;},
    enter(start){
      ++attempts;
      offset=(attempts-1)*stride;
      if(offset>=storage.length)throw Error('Queue trace full');
      storage[offset]=++frame;
      storage[offset+1]=request;
      storage[offset+2]=start;
      request=NaN;
    },
    submit(start){
      if(Number.isFinite(storage[offset+3]))++invalid;
      storage[offset+3]=start;
    },
    returned(stop){storage[offset+4]=stop;},
    promise(start,done){
      if(Number.isFinite(storage[offset+5]))++invalid;
      storage[offset+5]=start;
      last=done;
      return offset;
    },
    done(i,end){storage[i+6]=end;},
    async report(){
      await last;
      const trace=[];
      for(let i=0;i<attempts;++i){
        const row=Array.from(storage.subarray(i*stride,(i+1)*stride));
        if(!row.every(Number.isFinite))throw Error('Incomplete JS queue timestamp');
        trace.push(row);
      }
      return {mode:'queue-timing',attempts,samples:trace.length,invalid,trace};
    },
  };
}

export function install(observer){
  return '{const pacificQueueTiming=('+timing.toString()+')();\n'+observer+'\n}';
}
