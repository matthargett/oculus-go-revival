// SPDX-License-Identifier: BSD-3-Clause
// Keep the first ten seconds comparable and also report the whole minute.
const duration=['const BENCHMARK_MEASURE_MS = 10000;','const BENCHMARK_MEASURE_MS = 60000;'];
const hashes={
  'a9840f92bb21d82ac8fc3e74a6c4f39670f126b271b163a68233351db22c539a':'786e3c938af7c02dfd0b5bcf79508130e97a2556402893225d263aad9df37c23',
  '913954d1f8e768b491dabcfc8edc4add452c5e60bf56de557287f090e6391588':'79a6cbd3a5789c3a33a0a71ff66ca91bf83aa6a4c806d3957a2d5e2ed15f3e21',
  '3ed07b3b1ee0b005e34e96824cb5990e1c2d00470685362eab1f219f3238f60a':'d029dff1d8de7b5b929539e6a6b9e55d972850908247b10529ecfc6dd80b6e3b',
};

export function minute(){
  const windows=[],timestamps=[],arrivals=[];
  let last=0;
  function interval(from,to){
    const frames=to-from,ms=timestamps[to]-timestamps[from],wallMs=arrivals[to]-arrivals[from];
    const gaps=arrivals.slice(from+1,to+1).map((t,i)=>t-arrivals[from+i]).sort((a,b)=>a-b);
    return {frames,ms,wallMs,fps:1000*frames/ms,wallFps:1000*frames/wallMs,
      p95Gap:gaps[Math.ceil(frames*0.95)-1],maxGap:gaps[frames-1]};
  }
  return {
    mark(timestamp,wall,warmupStart){
      if(windows.length===6||warmupStart===undefined||timestamp-warmupStart<5000)return;
      timestamps.push(timestamp);
      arrivals.push(wall);
      const i=timestamps.length-1;
      if(timestamp-timestamps[0]>=(windows.length+1)*10000){
        windows.push(interval(last,i));
        last=i;
      }
    },
    report(){
      const total=last?interval(0,last):null;
      const ordered=timestamps.every((t,i)=>!i||t>timestamps[i-1]&&arrivals[i]>arrivals[i-1]);
      const complete=ordered&&windows.length===6&&total.ms>=60000;
      return {windows,total,ordered,complete,
        all37:complete&&windows.every(w=>w.fps>=37&&w.wallFps>=37)};
    },
  };
}

export function configureMinute(run,pass){
  const page=run.catalog[run.assets[0]];
  if(run.variant!=='diagnostic-lod-benchmark-1-bundle-original-two'||
      (pass&&!['tile','reuse','compact','combined','clustered','split','split-combined','split-clustered','strip','strip-combined','split-strip'].includes(pass))||
      !Object.hasOwn(hashes,page.after))throw Error('Use full quality and no instrumentation for a minute');
  page.after=hashes[page.after];
  page.edits.push(duration);
  run.observer=run.observer
    .replace('// OPTIONAL_MINUTE_SETUP','const sustained=('+minute.toString()+')(); self.__xrSustain=sustained.report;')
    .replace('// OPTIONAL_MINUTE_MARK','sustained.mark(params[0],start,load?.warmup);');
}
