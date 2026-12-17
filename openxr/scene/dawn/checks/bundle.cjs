const esbuild = require('./node/node_modules/esbuild');
const path = require('node:path');
esbuild.build({
  entryPoints:['cts-entry.js'], outfile:'quick-cts.js', bundle:true, target:'es2022',
  external:["perf_hooks"], banner:{js:"globalThis.performance ??= {now:()=>Date.now()}; globalThis.step_timeout=()=>{throw Error('Asynchronous CTS cases require an event loop')};"},
  tsconfigRaw:{compilerOptions:{target:"es2022"}},
  plugins:[{name:'native',setup(build){
    build.onResolve({filter:/\/gpu_test\.js$/}, ()=>({path:path.resolve('gpu-fixture.js')}));
  }}]
}).catch(()=>process.exitCode=1);
