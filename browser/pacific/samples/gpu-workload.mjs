// SPDX-License-Identifier: BSD-3-Clause
// Additional controls on the native mesh. The input, old transform hashes
// and all options are checked in setup() and configureGPU respectively.
import fs from 'node:fs';

export function configureGPU(run,mode){
  const page=run.catalog[run.assets[0]],renderer=run.catalog[run.assets[1]];
  if(page.after!=='913954d1f8e768b491dabcfc8edc4add452c5e60bf56de557287f090e6391588'||
      renderer.after!=='01bf7f4e16a92b13f938ef64cc407f5f19fa19a9ef837d926539e47c5d8165aa'||
      run.variant!=='diagnostic-lod-benchmark-1-bundle-original-two')throw Error('Expected pinned native controls');
  if(!['profile','profile-resolve','no-msaa','no-ripple'].includes(mode))
    throw Error('Unknown pass control');
  if(mode?.startsWith('profile')){
    const hooks=fs.readFileSync(new URL('./gpu-pass.js',import.meta.url),'utf8');
    run.observer=run.observer.replace('// OPTIONAL_GPU_ORIGINALS',
      'const raw={begin:self.GPUCommandEncoder?.prototype.beginRenderPass,bundles:self.GPURenderPassEncoder?.prototype.executeBundles};')
      .replace('// OPTIONAL_GPU_OBSERVER',
      ' ('+hooks+'\n)({mode:'+JSON.stringify(mode)+',raw,observe,issue,summary,active:()=>!!now,measuring:()=>measure});');
  }
}
