// SPDX-License-Identifier: BSD-3-Clause
// The page still measures every callback. Slow only the host's CDP polling
// between known score boundaries. Retain two polls per stall threshold.
export function delay(sample,minute){
  const session=sample?.sessions?.find(s=>s.mode==='immersive-vr');
  const load=session?.firstLoad;
  if(!load||session.status!=='started'||!Number.isFinite(session.last)||
     sample.errors?.length||sample.packed?.errors?.length)return 300;
  const end=load.start===undefined?load.warmup+5000:load.start+(minute?60000:10000);
  return Math.max(300,Math.min(minute?750:2500,Math.floor(end-session.last-250)));
}

// Keep the switch lexical, confined to the driver script in this one tab.
export function scope(script){
  return '{const pacificCompactObserver=true;\n'+script+'\n}';
}
