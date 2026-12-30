// SPDX-License-Identifier: BSD-3-Clause
// Desktop check of one workload page. Headless Chromium has no XR device, so
// an emulated runtime (IWER, from PACIFIC_IWER) stands in for the headset and
// xr-input.js runs on top of it exactly as it does on the device. This proves
// page logic and controller handling, not performance and not the browser's
// own XR code.
//
//   PACIFIC_IWER=/path/to/iwer.min.js node smoke.mjs 'pages/three-radiance.html?api=webgl2' [seconds]
//
// PACIFIC_INPUT='{"hands":true,"controllers":2,"head":"6dof"}' sets the scripted
// input (xr-input.js). The output's `seen` is what the page was given during
// the session (pages/xr-status.js); xr.xr is the page's own account of it.
import fs from 'node:fs';
import path from 'node:path';
import {createRequire} from 'node:module';
import {serve} from './serve.mjs';

const here = path.dirname(new URL(import.meta.url).pathname);
const [target, seconds = '6'] = process.argv.slice(2);
if (!target) throw Error('usage: node smoke.mjs <page under build/site> [seconds]');
// require() also finds a globally installed Playwright; import() does not.
const {chromium} = createRequire(import.meta.url)('playwright');
const {server, port} = await serve(path.join(here, 'build/site'));
const browser = await chromium.launch({channel: 'chromium', args: ['--enable-unsafe-webgpu', '--enable-unsafe-swiftshader',
  '--use-angle=vulkan', '--use-vulkan=swiftshader', '--enable-features=Vulkan', '--ignore-gpu-blocklist']});
const log = [];
let failed = false;
try {
  const page = await browser.newPage();
  page.on('console', m => { if (['error', 'warning'].includes(m.type())) log.push(`${m.type()}: ${m.text().slice(0, 300)}`); });
  page.on('pageerror', e => log.push(`pageerror: ${String(e).slice(0, 300)}`));
  page.on('requestfailed', r => log.push(`requestfailed: ${r.url()}`));
  page.on('response', r => { if (r.status() >= 400) log.push(`http ${r.status()}: ${r.url()}`); });
  page.on('request', r => { if (!r.url().startsWith(`http://127.0.0.1:${port}/`) && !/^(data|blob):/.test(r.url())) log.push(`offsite: ${r.url()}`); });
  if (process.env.PACIFIC_IWER) {
    await page.addInitScript(fs.readFileSync(process.env.PACIFIC_IWER, 'utf8'));
    await page.addInitScript(() => {
      const device = new IWER.XRDevice(IWER.metaQuest3, {stereoEnabled: true});
      device.installRuntime({forceInstall: true});
      globalThis.__iwer = device;
    });
  }
  if (process.env.PACIFIC_INPUT) await page.addInitScript(`globalThis.__pacificInputConfig = ${JSON.stringify(JSON.parse(process.env.PACIFIC_INPUT))};`);
  await page.addInitScript(fs.readFileSync(path.join(here, 'xr-input.js'), 'utf8'));
  await page.goto(`http://127.0.0.1:${port}/${target}`);
  await page.waitForFunction(() => globalThis.__pacificWorkload?.ready === true, null, {timeout: 120000});
  const inline = await page.evaluate(() => ({...globalThis.__pacificWorkload.status}));
  let xr = null, input = null, seen = null;
  if (process.env.PACIFIC_IWER) {
    await page.evaluate(() => globalThis.__pacificWorkload.enterXR());
    await page.waitForTimeout(Number(seconds) * 1000);
    xr = await page.evaluate(() => ({...globalThis.__pacificWorkload.status}));
    input = await page.evaluate(() => ({...globalThis.__pacificInput.stats}));
    seen = await page.evaluate(() => globalThis.__pacificXR?.window(false) ?? null);
    failed = !(xr.xrFrames > 0 && input.select > 0 && input.poses > 0 && xr.selects > 0);
  }
  failed ||= log.some(l => /^(pageerror|offsite|requestfailed)/.test(l)) || (xr ?? inline).errors?.length > 0;
  console.log(JSON.stringify({target, inline, xr, input, seen, log}, null, 1));
} finally {
  await browser.close();
  server.close();
}
process.exit(failed ? 1 : 0);
