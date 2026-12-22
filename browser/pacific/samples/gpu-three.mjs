// SPDX-License-Identifier: BSD-3-Clause
// Apply after configuring the benchmark duration. Only the slot count changes.
const hashes={
  '913954d1f8e768b491dabcfc8edc4add452c5e60bf56de557287f090e6391588':'4f998b5f7190ee33a17c30531ceafa1bdf5eab34c767ba8f7728730f71d0d14b',
  '79a6cbd3a5789c3a33a0a71ff66ca91bf83aa6a4c806d3957a2d5e2ed15f3e21':'79c36ceebab142d5eeaa0c212159c62f82a0d5fc232b640054c6cdd463bc3db9',
};
export function configureThird(run,pass){
  const page=run.catalog[run.assets[0]];
  if(!['combined','profile-combined','profile-combined-resolve','profile-queue'].includes(pass)||
      !run.variant.startsWith('diagnostic-lod-benchmark-1-bundle-original-two')||
      !Object.hasOwn(hashes,page.after))throw Error('Use three slots only with native combined');
  const call=n=>'afterSubmit(session,device,next,'+n+',outstanding.get(session));';
  page.edits.push([call(2),call(3)]);
  page.after=hashes[page.after];
  run.variant=run.variant.replace('-original-two','-original-three');
}
