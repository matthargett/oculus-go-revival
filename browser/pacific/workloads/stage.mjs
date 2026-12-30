// SPDX-License-Identifier: BSD-3-Clause
// Build the offline workload site in build/site from the pinned downloads in
// locks/*.json plus this directory's pages. Every download is checked against
// its SHA-256. `--pin` records hashes for entries that have none yet.
//
//   node stage.mjs            fetch, verify, assemble
//   node stage.mjs --verify   verify an existing download cache, no network
//   node stage.mjs --pin      also write missing hashes back to the lock files
//   node stage.mjs --fetch <lock>   only bring the files of locks/<lock>.json into the cache, checked;
//                                   build/site is not touched. With --verify: check them, no network
//
// A lock with a `samples` block (locks/samples.json) is the Immersive Web
// sample tree. Its files are staged like any other, then corrected and pointed
// at local copies of their two CDN imports, from the pins and corrections the
// samples harness already keeps in ../samples. See samples() below.
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';

const here = path.dirname(new URL(import.meta.url).pathname);
const flags = new Set(process.argv.slice(2));
// `--external app.workload.json` also copies that app's files. See README.md.
const cache = path.join(here, 'build/cache'), site = path.join(here, 'build/site');
const sha = buf => crypto.createHash('sha256').update(buf).digest('hex');
let bytes = 0, count = 0;

// One pinned download, from the cache when it is there. A wrong hash removes the cached copy.
async function pinned(url, digest, label) {
  const key = path.join(cache, sha(Buffer.from(url)));
  if (!fs.existsSync(key)) {
    if (flags.has('--verify')) throw Error(`${label} is not in the cache`);
    const response = await fetch(url, {redirect: 'follow'});
    if (!response.ok) throw Error(`${url}: HTTP ${response.status}`);
    fs.writeFileSync(key, Buffer.from(await response.arrayBuffer()));
  }
  const data = fs.readFileSync(key);
  if (digest && sha(data) !== digest) { fs.rmSync(key); throw Error(`${label} has SHA-256 ${sha(data)}`); }
  return data;
}

// The sample tree after its files are in place. `plan` is the lock's samples block:
//   corrections  the harness's fixes.json: {path: {before, after, edits: [[from, to]]}}. Every entry for a
//                staged file is applied; the file must hash to `before` first and to `after` afterwards.
//   localize     [[url, site path]] replaced in every staged .html and .js, as the harness's server does.
//   deps         the harness's sources.lock ("sha256 name url" lines); names matching depsWanted are
//                fetched and placed under the tree.
// The two harness files are named relative to this directory. Returns what it did, for the log line.
export async function samples(plan, siteRoot, baseDir, fetchPinned) {
  const root = path.join(siteRoot, plan.root), done = {corrected: [], localized: 0, deps: 0};
  const read = name => fs.readFileSync(path.resolve(baseDir, name), 'utf8');
  for (const [name, fix] of Object.entries(JSON.parse(read(plan.corrections)))) {
    const file = path.join(root, name);
    if (!fs.existsSync(file)) continue;
    let text = fs.readFileSync(file, 'utf8');
    if (sha(Buffer.from(text)) !== fix.before) throw Error(`${name}: not the bytes its correction was written for`);
    for (const [from, to] of fix.edits) {
      if (text.split(from).length !== 2) throw Error(`${name}: a correction does not match exactly once`);
      text = text.replace(from, () => to);
    }
    if (sha(Buffer.from(text)) !== fix.after) throw Error(`${name}: corrected bytes have SHA-256 ${sha(Buffer.from(text))}`);
    fs.writeFileSync(file, text);
    done.corrected.push(name);
  }
  const walk = dir => fs.readdirSync(dir, {withFileTypes: true}).flatMap(e => e.isDirectory() ? walk(path.join(dir, e.name)) : [path.join(dir, e.name)]);
  for (const file of walk(root).filter(f => /\.(html|js)$/.test(f))) {
    const text = fs.readFileSync(file, 'utf8'), local = plan.localize.reduce((t, [from, to]) => t.split(from).join(to), text);
    if (local !== text) { fs.writeFileSync(file, local); done.localized++; }
  }
  const wanted = new RegExp(plan.depsWanted);
  for (const line of read(plan.deps).split('\n').filter(Boolean)) {
    const [digest, name, url] = line.split(/\s+/);
    if (!wanted.test(name)) continue;
    if (!/^[0-9a-f]{64}$/.test(digest) || !/^deps\/[\w.\/-]+$/.test(name) || name.includes('..') || !/^https:\/\//.test(url)) throw Error(`${plan.deps}: bad entry ${name}`);
    const data = await fetchPinned(url, digest, name), out = path.join(root, name);
    fs.mkdirSync(path.dirname(out), {recursive: true});
    fs.writeFileSync(out, data);
    done.deps++;
  }
  return done;
}

async function main() {
  const locks = fs.readdirSync(path.join(here, 'locks')).filter(n => n.endsWith('.json')).sort();
  // `--fetch input-profiles` is how the tests' upstream files are fetched without staging the site.
  const only = flags.has('--fetch') ? `${process.argv[process.argv.indexOf('--fetch') + 1]}.json` : null;
  if (only && !locks.includes(only)) throw Error(`--fetch: no locks/${only}; the locks are ${locks.map(n => n.slice(0, -5)).join(', ')}`);
  if (!only) fs.rmSync(site, {recursive: true, force: true});
  fs.mkdirSync(cache, {recursive: true});
  for (const name of locks.filter(n => !only || n === only)) {
    const lockPath = path.join(here, 'locks', name), lock = JSON.parse(fs.readFileSync(lockPath, 'utf8'));
    let changed = false;
    for (const file of lock.files) {
      if (!/^https:\/\//.test(file.url) || !/^vendor\/[\w@.+\/-]+$/.test(file.to) || file.to.includes('..'))
        throw Error(`${name}: bad entry ${file.to}`);
      const pinning = !file.sha256 && flags.has('--pin');
      if (!file.sha256 && !pinning) throw Error(`${name}: ${file.to} has no SHA-256; run with --pin and review the diff`);
      const data = await pinned(file.url, file.sha256, `${name}: ${file.to}`);
      if (pinning) { file.sha256 = sha(data); file.bytes = data.length; changed = true; }
      bytes += data.length; count++;
      if (only) continue;
      const out = path.join(site, file.to);
      fs.mkdirSync(path.dirname(out), {recursive: true});
      fs.writeFileSync(out, data);
    }
    if (changed) fs.writeFileSync(lockPath, JSON.stringify(lock, null, 2) + '\n');
    if (only) { console.log(`${flags.has('--verify') ? 'verified' : 'fetched'} the ${count} pinned files of locks/${name}, ${bytes} bytes, in ${cache}`); return; }
    if (lock.samples) {
      const done = await samples(lock.samples, site, here, pinned);
      console.log(`samples at ${lock.samples.revision.slice(0, 8)}: corrected ${done.corrected.join(', ') || 'nothing'}, ` +
        `${done.localized} files pointed at local copies of their CDN imports, ${done.deps} pinned dependencies`);
    }
  }
  fs.cpSync(path.join(here, 'pages'), path.join(site, 'pages'), {recursive: true});
  fs.copyFileSync(path.join(here, 'xr-input.js'), path.join(site, 'xr-input.js'));
  // The input profiles of pages/profiles-own as a page fetches them: the tree the upstream asset build
  // makes (profilesList.json, <id>/profile.json, <id>/*.glb), made by that build's own merge code, which
  // is among the downloads of locks/input-profiles.json above and is read from the cache.
  const {build} = await import('./pages/profiles-own/tools/build.mjs');
  const own = build(path.join(site, 'pages/profiles-own/dist'));
  console.log(`profiles-own: ${own.profiles} profiles and ${own.models} models (${own.bytes} bytes) built into pages/profiles-own/dist/profiles`);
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
}

if (import.meta.url === `file://${process.argv[1]}`) await main();
