// SPDX-License-Identifier: BSD-3-Clause
// Build the offline workload site in build/site from the pinned downloads in
// locks/*.json plus this directory's pages. Every download is checked against
// its SHA-256. `--pin` records hashes for entries that have none yet.
//
//   node stage.mjs            fetch, verify, assemble
//   node stage.mjs --verify   verify an existing download cache, no network
//   node stage.mjs --pin      also write missing hashes back to the lock files
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';

const here = path.dirname(new URL(import.meta.url).pathname);
const flags = new Set(process.argv.slice(2));
// `--external app.workload.json` also copies that app's files. See README.md.
const cache = path.join(here, 'build/cache'), site = path.join(here, 'build/site');
const sha = buf => crypto.createHash('sha256').update(buf).digest('hex');
let bytes = 0, count = 0;

fs.rmSync(site, {recursive: true, force: true});
fs.mkdirSync(cache, {recursive: true});
for (const name of fs.readdirSync(path.join(here, 'locks')).filter(n => n.endsWith('.json')).sort()) {
  const lockPath = path.join(here, 'locks', name), lock = JSON.parse(fs.readFileSync(lockPath, 'utf8'));
  let changed = false;
  for (const file of lock.files) {
    if (!/^https:\/\//.test(file.url) || !/^vendor\/[\w@.+\/-]+$/.test(file.to) || file.to.includes('..'))
      throw Error(`${name}: bad entry ${file.to}`);
    const key = path.join(cache, sha(Buffer.from(file.url)));
    if (!fs.existsSync(key)) {
      if (flags.has('--verify')) throw Error(`${name}: ${file.to} is not in the cache`);
      const response = await fetch(file.url, {redirect: 'follow'});
      if (!response.ok) throw Error(`${file.url}: HTTP ${response.status}`);
      fs.writeFileSync(key, Buffer.from(await response.arrayBuffer()));
    }
    const data = fs.readFileSync(key), digest = sha(data);
    if (!file.sha256 && flags.has('--pin')) { file.sha256 = digest; file.bytes = data.length; changed = true; }
    if (file.sha256 !== digest) { fs.rmSync(key); throw Error(`${name}: ${file.to} has SHA-256 ${digest}`); }
    const out = path.join(site, file.to);
    fs.mkdirSync(path.dirname(out), {recursive: true});
    fs.writeFileSync(out, data);
    bytes += data.length; count++;
  }
  if (changed) fs.writeFileSync(lockPath, JSON.stringify(lock, null, 2) + '\n');
}
fs.cpSync(path.join(here, 'pages'), path.join(site, 'pages'), {recursive: true});
fs.copyFileSync(path.join(here, 'xr-input.js'), path.join(site, 'xr-input.js'));
// An app kept outside this repository: copy its built files and mirrored assets.
const at = process.argv.indexOf('--external');
if (at > 0) {
  const file = path.resolve(process.argv[at + 1]), w = JSON.parse(fs.readFileSync(file, 'utf8'));
  for (const c of w.copy ?? []) {
    if (!/^[\w@.+\/-]+$/.test(c.to) || c.to.includes('..')) throw Error(`${file}: bad copy target ${c.to}`);
    fs.cpSync(path.resolve(path.dirname(file), c.from), path.join(site, c.to), {recursive: true});
  }
  console.log(`copied ${w.copy?.length ?? 0} external directories for ${w.id}`);
}
console.log(`staged ${count} pinned files, ${(bytes / 1048576).toFixed(1)} MiB, in ${site}`);
