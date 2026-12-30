// SPDX-License-Identifier: BSD-3-Clause
// Host test for pages/profiles-own: the input profiles and models this work wrote in the layout of
// webxr-input-profiles, checked with that project's own schemas, build code and library. No browser, and no
// network: those upstream files are not kept in this repository. locks/input-profiles.json names them and
//   node stage.mjs --fetch input-profiles
// fetches them into build/cache (git-ignored). Until that has run, every test that needs one is skipped with
// a message that names the command; the tests that need none still run, the first of them on the lock itself.
//   the lock, the notice, the change for the draft schema, and that no upstream file is in the repository
//   the fetched files are the pinned bytes and no file here is one of them with changes; the draft schema
//   differs from upstream's in one line
//   every profile against the upstream schemas, as the upstream build applies them and as they read
//   every model: binary glTF, the nodes its profile names, the size limit, the generator's bytes
//   the upstream motion-controllers library on every profile, with a stand-in for the scene graph
//   what the test page adds: profile lists and gamepad views of the pads (pages/pad-shapes.js), the staged tree
// Run: node --test
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import crypto from 'node:crypto';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';
import {assetProfiles, build, builtProfile, profilesList, registryProfiles, upstream} from './pages/profiles-own/tools/build.mjs';
import {apply, change, draftGamepadSchema} from './pages/profiles-own/tools/draft.mjs';
import {readGlb} from './pages/profiles-own/tools/glb.mjs';
import {GENERATOR, fileOf, models} from './pages/profiles-own/tools/models.mjs';
import {validator} from './pages/profiles-own/tools/schema.mjs';
import {CACHE, FETCH, LOCK, fetched, lock as readLock, missing, nameOf} from './pages/profiles-own/tools/upstream.mjs';

const here = path.dirname(new URL(import.meta.url).pathname), own = path.join(here, 'pages/profiles-own');
const sha = buffer => crypto.createHash('sha256').update(buffer).digest('hex');
const asModule = bytes => import('data:text/javascript;base64,' + bytes.toString('base64'));
const LIMIT = 65536;            // bytes, each model
const STANDARD = ['generic-gamepad', 'sony-dualshock-4', 'sony-dualsense', 'sony-dualsense-edge', 'microsoft-xbox', 'valve-steam-controller-2026'];
const SENSE = 'sony-psvr2-sense';
// Upstream ids this work refers to and does not carry. Read at the pinned commit: the profile exists there, with
// buttons [trigger, squeeze, null, thumbstick] and axes [null, null, thumbstick x, thumbstick y].
const UPSTREAM_FALLBACKS = ['generic-trigger-squeeze-thumbstick'];
const LIBRARY = '@webxr-input-profiles/motion-controllers/dist/motion-controllers.module.js';
const registry = registryProfiles(), assets = assetProfiles();
// The page's shape tables: a module without imports.
const shapes = await asModule(fs.readFileSync(path.join(here, 'pages/pad-shapes.js')));

// null, or why the tests that use an upstream file are skipped: one line with the command that fetches them.
const absent = missing();
// What those tests share, read once: the library as its package publishes it (a module without imports), the
// registry's schemas, the draft gamepad schema, and every model with the layout the upstream build gives it.
// A file that is in the cache with other bytes than the lock pins is refused when it is read. Each of those
// tests then fails with that refusal, and the test of the lock itself still runs.
const schemas = (dir, names) => names.map(n => JSON.parse(fetched(`packages/${dir}/schemas/${n}.schema.json`).toString('utf8')));
let MotionController, registrySchemas = [], draftGamepad = null, hands = [], refused = null;
if (!absent) try {
  ({MotionController} = await asModule(fetched(LIBRARY)));
  registrySchemas = schemas('registry', ['common', 'gamepad', 'layout', 'profile']);
  draftGamepad = draftGamepadSchema();
  hands = [...assets.keys()].flatMap(id => Object.keys(builtProfile(id).layouts).map(hand => ({id, hand, layout: builtProfile(id).layouts[hand], bytes: fs.readFileSync(fileOf(`${id}/${hand}.glb`))})));
} catch (error) { refused = error; }
const [, gamepadSchema, layoutSchema, profileSchema] = registrySchemas;
const withUpstream = (name, run) => test(name, {skip: absent ?? false}, () => { if (refused) throw refused; return run(); });

// The files git has or would add under this directory. Without git (a copy of this directory outside a
// checkout): every file but build/.
function listed() {
  const walk = dir => fs.readdirSync(dir, {withFileTypes: true}).flatMap(e => e.isDirectory() ? walk(path.join(dir, e.name)) : [path.join(dir, e.name)]);
  const git = spawnSync('git', ['ls-files', '-z', '--cached', '--others', '--exclude-standard'], {cwd: here, encoding: 'utf8'});
  const viaGit = git.status === 0 && git.stdout.length > 0;
  const files = (viaGit ? git.stdout.split('\0').filter(Boolean) : fs.readdirSync(here).filter(n => !['build', 'node_modules', '.git'].includes(n))
    .flatMap(n => fs.statSync(path.join(here, n)).isDirectory() ? walk(path.join(here, n)).map(f => path.relative(here, f)) : [n]))
    .filter(name => fs.existsSync(path.join(here, name)));
  return {files, viaGit};
}

test('profiles-own: the lock pins every upstream file, each with its licence, and none is in the repository', t => {
  const pin = readLock();
  assert.equal(pin.repository, 'https://github.com/immersive-web/webxr-input-profiles');
  assert.match(pin.commit, /^[0-9a-f]{40}$/);
  assert.match(pin.date, /^\d{4}-\d\d-\d\d$/);
  assert.equal(pin.files.length, 16);
  const root = `vendor/webxr-input-profiles/${pin.commit.slice(0, 12)}`, slug = pin.repository.slice('https://github.com/'.length);
  for (const entry of pin.files) {
    const name = nameOf(entry);
    // Pinned: bytes that cannot change under the address, their size and their SHA-256.
    assert.match(entry.sha256, /^[0-9a-f]{64}$/, name);
    assert.ok(Number.isInteger(entry.bytes) && entry.bytes > 0, name);
    assert.match(entry.path, /^[\w.-]+(\/[\w.-]+)*$/, name);
    assert.ok(!entry.path.split('/').includes('..'), name);
    if (entry.package) {
      // A published file: the package, its exact version and the path inside it.
      assert.deepEqual(Object.keys(entry), ['url', 'to', 'package', 'version', 'path', 'sha256', 'bytes'], name);
      assert.match(entry.package, /^@webxr-input-profiles\/[a-z-]+$/, name);
      assert.match(entry.version, /^\d+\.\d+\.\d+$/, name);
      assert.equal(entry.url, `https://cdn.jsdelivr.net/npm/${entry.package}@${entry.version}/${entry.path}`);
      assert.equal(entry.to, `vendor/webxr-input-profiles/${entry.package.split('/')[1]}@${entry.version}/${entry.path}`);
    } else if (entry.repository) {
      // A file of another repository: the entry names that repository and its commit, whole, as the address does.
      assert.deepEqual(Object.keys(entry), ['url', 'to', 'repository', 'commit', 'path', 'sha256', 'bytes'], name);
      assert.match(entry.repository, /^https:\/\/github\.com\/[\w.-]+\/[\w.-]+$/, name);
      assert.notEqual(entry.repository, pin.repository, name);
      assert.match(entry.commit, /^[0-9a-f]{40}$/, name);
      assert.equal(entry.url, `https://cdn.jsdelivr.net/gh/${entry.repository.slice('https://github.com/'.length)}@${entry.commit}/${entry.path}`);
      assert.ok(entry.to.startsWith(`${root}/packages/`), name);
    } else {
      // A file of the repository: the whole commit id is in the address.
      assert.deepEqual(Object.keys(entry), ['url', 'to', 'path', 'sha256', 'bytes'], name);
      assert.match(entry.path, /^packages\/(registry|assets)\//, name);
      assert.equal(entry.url, `https://cdn.jsdelivr.net/gh/${slug}@${pin.commit}/${entry.path}`);
      assert.equal(entry.to, `${root}/${entry.path}`);
    }
  }
  for (const key of ['url', 'to']) assert.equal(new Set(pin.files.map(e => e[key])).size, pin.files.length, key);
  assert.equal(new Set(pin.files.map(nameOf)).size, pin.files.length);
  // Each package's licence file is fetched with its files and staged beside them.
  const tops = new Set(pin.files.map(e => e.to.split('/').slice(0, e.package ? 3 : 5).join('/')));
  assert.deepEqual([...tops].sort(), [`${root}/packages/assets`, `${root}/packages/registry`, 'vendor/webxr-input-profiles/motion-controllers@1.0.0'].sort());
  for (const top of tops) assert.ok(pin.files.some(e => e.to === `${top}/LICENSE.md`), `${top} has no licence file`);
  assert.equal(pin.files.filter(e => e.path.endsWith('LICENSE.md')).length, 3);
  // The registry's licence file names its licence by an address and does not hold the text. The text is the one
  // file that comes from another repository, the SPDX licence list at a commit, and is staged beside that file.
  const text = pin.files.filter(e => e.repository);
  assert.deepEqual(text.map(e => [e.repository, e.path, e.to]),
    [['https://github.com/spdx/license-list-data', 'text/W3C-20150513.txt', `${root}/packages/registry/LICENSE.W3C-20150513.txt`]]);
  // The library is the one the workloads stage for the samples: one pin in two places.
  const staged = fs.readFileSync(path.join(here, '../samples/sources.lock'), 'utf8').split('\n').find(line => / deps\/motion\.js /.test(line));
  assert.equal(staged.split(/\s+/)[0], pin.files.find(e => nameOf(e) === LIBRARY).sha256);

  // The change for the draft schema is data about one place of one pinned file, and holds no text of it.
  const draft = change(), target = pin.files.find(e => nameOf(e) === draft.file);
  assert.deepEqual(Object.keys(draft), ['note', 'file', 'sha256', 'patch']);
  assert.equal(draft.file, 'packages/registry/schemas/gamepad.schema.json');
  assert.equal(draft.sha256, target.sha256);
  assert.deepEqual(draft.patch, [{op: 'add', path: '/properties/mapping/enum/-', value: 'standard'}]);
  // What applying it does, on a document made here; anything but an addition at the end of a list is refused.
  const made = {properties: {mapping: {enum: ['a']}, other: {enum: ['b']}}};
  apply(made, draft.patch[0]);
  assert.deepEqual(made, {properties: {mapping: {enum: ['a', 'standard']}, other: {enum: ['b']}}});
  assert.throws(() => apply(made, {op: 'replace', path: '/properties/mapping/enum/-', value: 1}), /not handled/);
  assert.throws(() => apply(made, {op: 'add', path: '/properties/mapping/enum/0', value: 1}), /not handled/);
  assert.throws(() => apply(made, {op: 'add', path: '/properties/missing/enum/-', value: 1}), /nothing at/);
  assert.throws(() => apply(made, {op: 'add', path: '/properties/mapping/-', value: 1}), /not a list/);

  // The notice names what is fetched and under which licence, and carries no licence text itself.
  const notice = fs.readFileSync(path.join(own, 'NOTICE.md'), 'utf8');
  for (const said of [pin.repository, pin.commit, pin.date, LOCK, FETCH, 'W3C Software and Document License', 'MIT', ...tops,
    text[0].repository, text[0].commit, text[0].path, path.basename(text[0].to)]) assert.ok(notice.includes(said), `NOTICE.md does not say ${said}`);
  for (const entry of pin.files.filter(e => e.package)) assert.ok(notice.includes(`${entry.package}\` ${entry.version}`), entry.package);
  assert.doesNotMatch(notice, /Permission is hereby granted|Permission to copy, modify|PROVIDED "AS IS"/i);

  // No upstream file is in the repository: of the files git has or would add under this directory, none has
  // the bytes of a pinned file, none has the name of one or lies in a directory called upstream, and none in
  // pages/profiles-own is a JSON Schema document. (A pinned file with changes under another name is looked
  // for in the next test, which needs the fetched files to compare with.)
  const {files, viaGit} = listed();
  t.diagnostic(`${files.length} files looked at, listed by ${viaGit ? 'git ls-files' : 'a walk of the directory (no git checkout here)'}`);
  assert.ok(files.includes('locks/input-profiles.json') && files.includes('pages/profiles-own/NOTICE.md') && files.length > 60);
  assert.ok(!files.some(name => name.startsWith('build/')), 'build/ is not ignored');
  const pinned = new Map(pin.files.map(e => [e.sha256, nameOf(e)])), sizes = new Set(pin.files.map(e => e.bytes));
  const bases = new Set(pin.files.flatMap(e => [path.basename(e.path), path.basename(e.to)]));
  for (const name of files) {
    const size = fs.statSync(path.join(here, name)).size, inOwn = name.startsWith('pages/profiles-own/');
    if (sizes.has(size)) assert.ok(!pinned.has(sha(fs.readFileSync(path.join(here, name)))), `${name} is a copy of upstream's ${pinned.get(sha(fs.readFileSync(path.join(here, name))))}`);
    // LICENSE.md is also what a licence file of this repository's own would be called; pages/profiles-own has none.
    assert.ok(!bases.has(path.basename(name)) || (!inOwn && path.basename(name) === 'LICENSE.md'), `${name} has the name of an upstream file`);
    assert.ok(!path.dirname(name).split('/').includes('upstream'), `${name} is in a directory called upstream`);
    // A schema would be upstream's, changed or not: pages/profiles-own keeps the change as data and no schema.
    if (inOwn && name.endsWith('.json')) {
      const document = JSON.parse(fs.readFileSync(path.join(here, name), 'utf8'));
      assert.ok(!Object.hasOwn(document, '$schema') && !Object.hasOwn(document, '$id'), `${name} is a JSON Schema document`);
    }
  }
});

withUpstream('profiles-own: the fetched upstream files are the pinned bytes, and no file here is one of them with changes', () => {
  const pin = readLock();
  for (const entry of pin.files) {
    const bytes = fetched(nameOf(entry));
    assert.equal(sha(bytes), entry.sha256, nameOf(entry));
    assert.equal(bytes.length, entry.bytes, nameOf(entry));
    // They are where stage.mjs keeps a download, under the hash of the address.
    assert.ok(bytes.equals(fs.readFileSync(path.join(here, CACHE, sha(Buffer.from(entry.url))))), nameOf(entry));
  }
  // No file here is a fetched file with changes, under whatever name: of the lines of 30 characters or more
  // that the sixteen have, no file here has three.
  const theirs = new Set(pin.files.flatMap(e => fetched(nameOf(e)).toString('utf8').split('\n').map(l => l.trim()).filter(l => l.length >= 30)));
  for (const name of listed().files) {
    const data = fs.readFileSync(path.join(here, name));
    if (data.includes(0)) continue;            // a model
    const shared = data.toString('utf8').split('\n').filter(l => theirs.has(l.trim())).length;
    assert.ok(shared < 3, `${name} shares ${shared} lines with the fetched upstream files`);
  }
  // Each licence file is one: the two MIT texts, and the registry's, which names the W3C licence by its address.
  // The text that file does not hold is the sixteenth file: the licence of that name, whole.
  const licence = name => fetched(name).toString('utf8');
  assert.match(licence('packages/assets/LICENSE.md'), /^MIT License\s+Copyright \(c\) 2019 Amazon\s+Permission is hereby granted/);
  assert.equal(licence('@webxr-input-profiles/motion-controllers/LICENSE.md'), licence('packages/assets/LICENSE.md'));
  assert.match(licence('packages/registry/LICENSE.md'), /W3C Software and Document License\]\(https:\/\/www\.w3\.org\/Consortium\/Legal\/copyright-software\)/);
  const w3c = licence('spdx/license-list-data/text/W3C-20150513.txt');
  assert.match(w3c, /^This work is being provided by the copyright holders under the following license\.\s+License\s+By obtaining and\/or copying this work/);
  assert.match(w3c, /Permission to copy, modify, and distribute this work[^]+The full text of this NOTICE[^]+W3C Software and Document Short Notice[^]+THIS WORK IS PROVIDED "AS IS,"[^]+remain with copyright holders\.\s*$/);
});

withUpstream('profiles-own: the draft gamepad schema is upstream\'s with one line changed, the line the README names', () => {
  // As parsed: the draft is upstream's schema with one more mapping value, and nothing else differs.
  assert.equal(draftGamepad.$id, gamepadSchema.$id);
  assert.deepEqual(draftGamepad.properties.mapping.enum, [...gamepadSchema.properties.mapping.enum, 'standard']);
  const without = structuredClone(draftGamepad);
  without.properties.mapping.enum.pop();
  assert.deepEqual(without, gamepadSchema);
  // As text: the README of the directory says which line an upstream change would touch, how it reads and how
  // it would read. That line of the fetched file reads so, and the file with it changed so is the draft.
  const readme = fs.readFileSync(path.join(own, 'README.md'), 'utf8');
  const said = /`packages\/registry\/schemas\/gamepad\.schema\.json`, line (\d+):\s+`([^`]+)`/.exec(readme), would = /this line reading\s+`([^`]+)`/.exec(readme);
  assert.ok(said && would, 'README.md no longer names the line');
  const [line, now, then] = [Number(said[1]), said[2], would[1]], theirs = fetched(change().file).toString('utf8').split('\n');
  assert.equal(line, 12);
  assert.equal(theirs[line - 1].trim(), now);
  assert.equal(theirs.filter(text => text.includes('"enum"')).length, 2);            // the other is the axis names
  const ours = theirs.map((text, i) => i === line - 1 ? text.replace(now, then) : text);
  assert.notEqual(ours[line - 1], theirs[line - 1]);
  assert.deepEqual(JSON.parse(ours.join('\n')), draftGamepad);
});

withUpstream('profiles-own: every registry profile passes the upstream schema as the upstream build applies it, and upstream\'s own checks', () => {
  assert.deepEqual([...registry.keys()].sort(), [...STANDARD, SENSE].sort());
  const check = validator(registrySchemas);
  for (const {id, vendor, profile} of registry.values()) {
    assert.deepEqual(check(profileSchema, profile), [], id);
    assert.doesNotThrow(() => upstream().validateRegistryProfile(profile), id);
    // The registry's README: the file is named for the id, in the folder of the id's first part.
    assert.equal(profile.profileId, id);
    assert.equal(vendor, id.split('-')[0], id);
  }
  // Why the schema passes a mapping it does not list: the layout schema reaches the gamepad schema through a
  // key that is not "$ref", and a validator passes over a key it does not know.
  assert.deepEqual([...check.skipped], [`${layoutSchema.$id} #ref`]);
  assert.deepEqual(layoutSchema.properties.gamepad, {'#ref': 'gamepad.schema.json'});
  // The checker does refuse what the schema does cover.
  const broken = structuredClone(registry.get(SENSE).profile);
  delete broken.layouts.left.selectComponentId;
  assert.deepEqual(check(profileSchema, broken).map(e => `${e.at} ${e.keyword}`), ['/layouts/left/selectComponentId required']);
});

withUpstream('profiles-own: the gamepad schema itself refuses mapping "standard" and nothing else; the draft accepts every file', () => {
  const theirs = validator(registrySchemas), draft = validator([registrySchemas[0], draftGamepad]);
  // The same profile schema with the layout's reference spelled "$ref": what the upstream build would check
  // once that line is corrected.
  const mended = structuredClone(layoutSchema);
  mended.properties.gamepad = {$ref: 'gamepad.schema.json'};
  const strict = validator([registrySchemas[0], gamepadSchema, mended, profileSchema]), strictDraft = validator([registrySchemas[0], draftGamepad, mended, profileSchema]);
  for (const {id, profile} of registry.values()) {
    const standard = STANDARD.includes(id);
    for (const [hand, layout] of Object.entries(profile.layouts)) {
      assert.equal(layout.gamepad.mapping, standard ? 'standard' : 'xr-standard', id);
      assert.deepEqual(theirs(gamepadSchema, layout.gamepad).map(e => `${e.at} ${e.keyword}`), standard ? ['/mapping enum'] : [], `${id} ${hand}`);
      assert.deepEqual(draft(draftGamepad, layout.gamepad), [], `${id} ${hand}`);
    }
    assert.deepEqual(strict(profileSchema, profile).map(e => `${e.at} ${e.keyword}`), standard ? ['/layouts/none/gamepad/mapping enum'] : [], id);
    assert.deepEqual(strictDraft(profileSchema, profile), [], id);
  }
});

test('profiles-own: fallbacks, as the registry\'s README asks and as the design fixes them', () => {
  for (const {id, profile} of registry.values()) {
    const list = profile.fallbackProfileIds;
    for (const fallback of list) assert.ok(registry.has(fallback) || UPSTREAM_FALLBACKS.includes(fallback), `${id} falls back to ${fallback}`);
    if (id.startsWith('generic-')) assert.deepEqual(list, [], id);
    else { assert.ok(list.length >= 1, id); assert.match(list.at(-1), /^generic-/, id); }
    assert.ok(!list.includes(id));
  }
  // A Sense is an xr-standard input source; its list must still end where the runtime's ends today.
  assert.deepEqual(registry.get(SENSE).profile.fallbackProfileIds, ['generic-trigger-squeeze-thumbstick']);
  for (const id of STANDARD.filter(i => i !== 'generic-gamepad')) assert.equal(registry.get(id).profile.fallbackProfileIds.at(-1), 'generic-gamepad', id);
  assert.deepEqual(registry.get('sony-dualsense-edge').profile.fallbackProfileIds, ['sony-dualsense', 'generic-gamepad']);
});

test('profiles-own: the game pad class: every profile begins with the layout of generic-gamepad', () => {
  const generic = registry.get('generic-gamepad').profile.layouts.none;
  assert.equal(generic.gamepad.buttons.length, 17);
  assert.equal(generic.gamepad.axes.length, 4);
  assert.deepEqual(generic.gamepad.buttons, ['standard-face-bottom', 'standard-face-right', 'standard-face-left', 'standard-face-top', 'standard-left-shoulder',
    'standard-right-shoulder', 'standard-left-trigger', 'standard-right-trigger', 'standard-center-left', 'standard-center-right', 'standard-left-thumbstick',
    'standard-right-thumbstick', 'standard-dpad-up', 'standard-dpad-down', 'standard-dpad-left', 'standard-dpad-right', 'standard-center']);
  assert.deepEqual(generic.gamepad.axes.map(a => `${a.componentId} ${a.axis}`), ['standard-left-thumbstick x-axis', 'standard-left-thumbstick y-axis',
    'standard-right-thumbstick x-axis', 'standard-right-thumbstick y-axis']);
  for (const id of STANDARD) {
    const {layouts} = registry.get(id).profile;
    assert.deepEqual(Object.keys(layouts), ['none'], id);
    // A page that knows only the fallback reads the same control at the same index.
    assert.deepEqual(layouts.none.gamepad.buttons.slice(0, 17), generic.gamepad.buttons, id);
    assert.deepEqual(layouts.none.gamepad.axes.slice(0, 4), generic.gamepad.axes, id);
    for (const [name, component] of Object.entries(generic.components)) assert.deepEqual(layouts.none.components[name], component, `${id} ${name}`);
    assert.equal(layouts.none.selectComponentId, 'standard-face-bottom', id);
    // Past the standard part, no name begins with the prefix the class reserves.
    for (const name of Object.keys(layouts.none.components).filter(n => !(n in generic.components))) assert.doesNotMatch(name, /^(xr-)?standard-/, `${id} ${name}`);
  }
  // What each device adds, by index. The Steam order is Chromium's desktop mapping (README.md).
  const extra = id => registry.get(id).profile.layouts.none.gamepad.buttons.slice(17);
  assert.deepEqual(extra('sony-dualshock-4'), ['touchpad']);
  assert.deepEqual(extra('sony-dualsense'), ['touchpad']);
  assert.deepEqual(registry.get('sony-dualsense-edge').profile.layouts, registry.get('sony-dualsense').profile.layouts);
  assert.deepEqual(extra('microsoft-xbox'), ['share-button']);
  assert.deepEqual(extra('valve-steam-controller-2026'), ['quick-access', 'left-touchpad', 'right-touchpad', 'left-grip', 'right-grip', 'left-grip-lower', 'right-grip-lower']);
});

test('profiles-own: the Sense is an xr-standard source with the fallback\'s layout first', () => {
  const {layouts} = registry.get(SENSE).profile;
  assert.deepEqual(Object.keys(layouts).sort(), ['left', 'right']);
  for (const [hand, faces] of [['left', ['square-button', 'triangle-button']], ['right', ['cross-button', 'circle-button']]]) {
    const {gamepad, components, selectComponentId} = layouts[hand];
    assert.equal(gamepad.mapping, 'xr-standard');
    assert.equal(selectComponentId, 'xr-standard-trigger');
    assert.deepEqual(gamepad.buttons, ['xr-standard-trigger', 'xr-standard-squeeze', null, 'xr-standard-thumbstick', ...faces]);
    assert.deepEqual(gamepad.axes, [null, null, {componentId: 'xr-standard-thumbstick', axis: 'x-axis'}, {componentId: 'xr-standard-thumbstick', axis: 'y-axis'}]);
    // What a page never sees is in the profile as reserved, and has no place in the gamepad.
    const reserved = Object.keys(components).filter(name => components[name].reserved);
    assert.deepEqual(reserved, [hand === 'left' ? 'create-button' : 'options-button', 'ps-button']);
    for (const name of reserved) assert.ok(!gamepad.buttons.includes(name));
  }
});

withUpstream('profiles-own: every asset profile passes the upstream asset schema and builds with the upstream code', () => {
  const assetSchemas = schemas('assets', ['common', 'layout', 'profile', 'visualResponses']), check = validator(assetSchemas), main = assetSchemas[2];
  // sony-dualsense-edge has a registry profile only: a library looks its model up under its fallback.
  assert.deepEqual([...assets.keys()].sort(), [...STANDARD.filter(id => id !== 'sony-dualsense-edge'), SENSE].sort());
  for (const {id, info, models: files} of assets.values()) {
    assert.deepEqual(check(main, info), [], id);
    const built = builtProfile(id);
    assert.equal(built.profileId, id);
    assert.deepEqual(built.fallbackProfileIds, registry.get(id).profile.fallbackProfileIds);
    assert.deepEqual(Object.keys(built.layouts).sort(), Object.keys(registry.get(id).profile.layouts).sort());
    for (const [hand, layout] of Object.entries(built.layouts)) {
      assert.equal(layout.assetPath, `${hand}.glb`);
      assert.equal(layout.rootNodeName, `${id.replaceAll('-', '_')}_${hand}`);
      assert.ok(files.includes(layout.assetPath), `${id}/${layout.assetPath}`);
    }
    assert.deepEqual(files, Object.keys(built.layouts).map(hand => `${hand}.glb`).sort(), id);
  }
  assert.deepEqual(Object.keys(profilesList()).sort(), [...assets.keys()].sort());
});

// ----- the models -----
// Every node name a layout hands to a library.
function named(layout) {
  const names = {roots: [layout.rootNodeName], transforms: [], visible: [], touchPoints: []};
  for (const component of Object.values(layout.components)) {
    names.roots.push(component.rootNodeName);
    if (component.touchPointNodeName) names.touchPoints.push(component.touchPointNodeName);
    for (const r of Object.values(component.visualResponses)) {
      if (r.valueNodeProperty === 'transform') names.transforms.push([r.valueNodeName, r.minNodeName, r.maxNodeName, component.rootNodeName]);
      else names.visible.push(r.valueNodeName);
    }
  }
  return names;
}

withUpstream('profiles-own: every model is binary glTF, small, and has every node its profile names', () => {
  assert.equal(hands.length, 7);
  for (const {id, hand, layout, bytes} of hands) {
    const label = `${id}/${hand}.glb`, {json: gltf, bin} = readGlb(bytes);
    assert.ok(bytes.length <= LIMIT, `${label} is ${bytes.length} bytes`);
    assert.equal(gltf.asset.version, '2.0');
    assert.equal(gltf.asset.generator, GENERATOR);
    // Geometry and plain colours only: nothing that could carry someone else's picture or rig.
    for (const key of ['images', 'textures', 'samplers', 'animations', 'skins', 'cameras', 'extensionsUsed', 'extensionsRequired', 'extensions', 'extras']) assert.ok(!(key in gltf), `${label} has ${key}`);
    assert.deepEqual(Object.keys(gltf.asset).sort(), ['generator', 'version']);
    assert.equal(gltf.buffers.length, 1);
    assert.equal(gltf.buffers[0].byteLength, bin.length);
    assert.ok(!('uri' in gltf.buffers[0]));
    for (const material of gltf.materials) assert.deepEqual(Object.keys(material).filter(k => k !== 'emissiveFactor').sort(), ['name', 'pbrMetallicRoughness'], label);
    // The tree: every node once, under the one root the profile names.
    const parent = new Map(), names = gltf.nodes.map(n => n.name);
    gltf.nodes.forEach((n, i) => { for (const c of n.children ?? []) { assert.ok(!parent.has(c), label); parent.set(c, i); } });
    assert.equal(new Set(names).size, names.length, `${label}: a node name is used twice`);
    assert.deepEqual(gltf.scenes[gltf.scene].nodes.map(i => names[i]), [layout.rootNodeName]);
    assert.equal(parent.size, gltf.nodes.length - 1);
    const index = name => { const i = names.indexOf(name); assert.ok(i >= 0, `${label} has no node ${name}`); return i; };
    const under = (i, top) => { for (let at = i; at !== undefined; at = parent.get(at)) if (at === top) return true; return false; };
    const wanted = named(layout);
    for (const name of wanted.roots) index(name);
    for (const [value, min, max, root] of wanted.transforms) {
      // The three of one response are siblings, inside their component.
      assert.equal(parent.get(index(min)), parent.get(index(value)), `${label} ${min}`);
      assert.equal(parent.get(index(max)), parent.get(index(value)), `${label} ${max}`);
      assert.ok(under(index(value), index(root)), `${label} ${value}`);
      for (const end of [min, max]) assert.ok(!gltf.nodes[index(end)].children && !('mesh' in gltf.nodes[index(end)]), `${label} ${end} is not a bare transform`);
    }
    for (const name of wanted.visible) assert.ok(wanted.touchPoints.includes(name) && !('mesh' in gltf.nodes[index(name)]), `${label} ${name}`);
    // Every component shows something that moves with it.
    for (const component of Object.values(layout.components)) {
      const moving = gltf.nodes.map((n, i) => i).filter(i => 'mesh' in gltf.nodes[i] && under(i, index(component.visualResponses[`${component.rootNodeName}_pressed`].valueNodeName)));
      assert.ok(moving.length >= 1, `${label}: nothing is drawn under ${component.rootNodeName}_pressed_value`);
    }
    // The data: positions and unit normals of the same count, indices inside them, all inside the buffer.
    for (const view of gltf.bufferViews) assert.ok(view.byteOffset % 4 === 0 && view.byteOffset + view.byteLength <= bin.length, label);
    assert.ok(gltf.meshes.length >= 1);
    for (const mesh of gltf.meshes) for (const primitive of mesh.primitives) {
      assert.deepEqual(Object.keys(primitive.attributes).sort(), ['NORMAL', 'POSITION']);
      const [position, normal, indices] = [primitive.attributes.POSITION, primitive.attributes.NORMAL, primitive.indices].map(a => gltf.accessors[a]);
      const data = (accessor, Type, width) => { const view = gltf.bufferViews[accessor.bufferView]; return new Type(bin.buffer, bin.byteOffset + view.byteOffset, accessor.count * width); };
      assert.deepEqual([position.componentType, position.type, normal.componentType, normal.type, indices.componentType, indices.type], [5126, 'VEC3', 5126, 'VEC3', 5123, 'SCALAR']);
      assert.equal(normal.count, position.count);
      assert.equal(indices.count % 3, 0);
      const p = data(position, Float32Array, 3), n = data(normal, Float32Array, 3), i = data(indices, Uint16Array, 1);
      assert.ok(i.every(k => k < position.count), label);
      for (let k = 0; k < n.length; k += 3) assert.ok(Math.abs(Math.hypot(n[k], n[k + 1], n[k + 2]) - 1) < 1e-3, label);
      for (let axis = 0; axis < 3; axis++) {
        let low = Infinity, high = -Infinity;
        for (let k = axis; k < p.length; k += 3) { low = Math.min(low, p[k]); high = Math.max(high, p[k]); }
        assert.deepEqual([position.min[axis], position.max[axis]], [low, high], label);
        // Metres: a controller, not a building.
        assert.ok(low > -0.2 && high < 0.2, label);
      }
    }
  }
});

withUpstream('profiles-own: the generator gives the same bytes every time, and they are the files that are there', () => {
  const first = models(), second = models();
  assert.deepEqual([...first.keys()].sort(), hands.map(h => `${h.id}/${h.hand}.glb`).sort());
  for (const [name, bytes] of first) {
    assert.ok(bytes.equals(second.get(name)), `${name}: two runs differ`);
    assert.ok(bytes.equals(fs.readFileSync(fileOf(name))), `${name} is not what tools/models.mjs writes; run node pages/profiles-own/tools/models.mjs`);
  }
  // The two Sense files are mirror images, not one file twice.
  assert.ok(!first.get(`${SENSE}/left.glb`).equals(first.get(`${SENSE}/right.glb`)));
});

// ----- the upstream library on the profiles, with a stand-in for the scene graph -----
// The nodes of a model as objects with what a library's user sets: position, quaternion, visible.
const mul = (a, b) => [a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
  a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]];
const turn = (q, v) => mul(mul(q, [...v, 0]), [-q[0], -q[1], -q[2], q[3]]).slice(0, 3);
const lerp = (a, b, t) => a.map((v, i) => v + (b[i] - v) * t);
function slerp(a, b, t) {
  let dot = a.reduce((s, v, i) => s + v * b[i], 0);
  const to = dot < 0 ? b.map(v => -v) : b;
  dot = Math.abs(dot);
  if (dot > 0.999999) return lerp(a, to, t);
  const angle = Math.acos(dot);
  return a.map((v, i) => (Math.sin((1 - t) * angle) * v + Math.sin(t * angle) * to[i]) / Math.sin(angle));
}
function sceneOf(bytes) {
  const {json: gltf} = readGlb(bytes);
  const nodes = gltf.nodes.map(n => ({name: n.name, position: [...(n.translation ?? [0, 0, 0])], quaternion: [...(n.rotation ?? [0, 0, 0, 1])], visible: true, parent: null}));
  gltf.nodes.forEach((n, i) => { for (const c of n.children ?? []) nodes[c].parent = nodes[i]; });
  const get = name => nodes.find(n => n.name === name);
  // Where a point of a node's own frame is in the model's frame.
  const place = (name, point = [0, 0, 0]) => { let p = point; for (let n = get(name); n; n = n.parent) p = turn(n.quaternion, p).map((v, i) => v + n.position[i]); return p; };
  return {get, place, snapshot: () => JSON.stringify(nodes.map(n => [n.position, n.quaternion, n.visible]))};
}
// What a user of the library does on every frame; three.js's XRControllerModel.updateMatrixWorld is this loop.
function show(controller, scene) {
  controller.updateFromGamepad();
  for (const component of Object.values(controller.components)) for (const r of Object.values(component.visualResponses)) {
    const value = scene.get(r.valueNodeName);
    if (r.valueNodeProperty === 'visibility') value.visible = r.value;
    else {
      value.quaternion = slerp(scene.get(r.minNodeName).quaternion, scene.get(r.maxNodeName).quaternion, r.value);
      value.position = lerp(scene.get(r.minNodeName).position, scene.get(r.maxNodeName).position, r.value);
    }
  }
}
const idle = () => ({pressed: false, touched: false, value: 0});
function rig({id, hand, bytes}) {
  const profile = builtProfile(id), gamepad = registry.get(id).profile.layouts[hand].gamepad;
  const pad = {buttons: gamepad.buttons.map(idle), axes: gamepad.axes.map(() => 0)};
  const source = {handedness: hand, profiles: [id, ...profile.fallbackProfileIds], gamepad: pad};
  const controller = new MotionController(source, profile, `${id}/${hand}.glb`), scene = sceneOf(bytes);
  return {profile, pad, controller, scene, components: profile.layouts[hand].components};
}
const close = (a, b, tolerance = 2e-6) => a.every((v, i) => Math.abs(v - b[i]) <= tolerance);
const sameTurn = (a, b) => Math.abs(Math.abs(a.reduce((s, v, i) => s + v * b[i], 0)) - 1) < 1e-6;

withUpstream('profiles-own: the upstream library builds a MotionController from every profile, and at rest the model is as its file has it', () => {
  for (const h of hands) {
    const {controller, scene, components} = rig(h), label = `${h.id} ${h.hand}`;
    assert.equal(controller.id, h.id);
    // Reserved components are in the registry profile and not in the built one: a library never sees them.
    assert.deepEqual(Object.keys(controller.components).sort(), Object.keys(components).sort());
    const before = scene.snapshot();
    show(controller, scene);
    // A value node is written where rest puts it: at its min node for a button, halfway for an axis.
    const after = JSON.parse(scene.snapshot()), was = JSON.parse(before);
    after.forEach(([position, quaternion, visible], i) => {
      assert.ok(close(position, was[i][0]) && sameTurn(quaternion, was[i][1]), `${label}: node ${i} is not at rest in the file`);
      void visible;
    });
    // Only a touch point is hidden at rest.
    for (const component of Object.values(components)) if (component.touchPointNodeName) assert.equal(scene.get(component.touchPointNodeName).visible, false, label);
  }
});

withUpstream('profiles-own: every control moves its own nodes, and only those', () => {
  let moved = 0;
  for (const h of hands) {
    const {pad, controller, scene, components} = rig(h), label = `${h.id} ${h.hand}`;
    show(controller, scene);
    const rest = scene.snapshot();
    const own = name => Object.values(components[name].visualResponses).map(r => r.valueNodeName);
    const others = name => Object.keys(components).filter(n => n !== name).flatMap(own);
    const state = names => JSON.stringify(names.map(n => { const node = scene.get(n); return [node.position, node.quaternion, node.visible]; }));
    for (const [name, component] of Object.entries(components)) {
      const {button, xAxis, yAxis} = component.gamepadIndices, base = component.rootNodeName, elsewhere = state(others(name));
      const pressed = component.visualResponses[`${base}_pressed`];
      // Fully pressed: the value node is where the max node is, and that is not where the min node is.
      pad.buttons[button] = {pressed: true, touched: true, value: 1};
      show(controller, scene);
      const [value, min, max] = [pressed.valueNodeName, pressed.minNodeName, pressed.maxNodeName].map(scene.get);
      assert.ok(close(value.position, max.position) && sameTurn(value.quaternion, max.quaternion), `${label} ${name} pressed`);
      assert.ok(!close(min.position, max.position, 5e-4) || !sameTurn(min.quaternion, max.quaternion), `${label} ${name}: pressing changes nothing`);
      assert.equal(state(others(name)), elsewhere, `${label}: ${name} moved another control`);
      // Half pressed is half way (a trigger's travel).
      pad.buttons[button] = {pressed: false, touched: true, value: 0.5};
      show(controller, scene);
      assert.ok(close(value.position, lerp(min.position, max.position, 0.5)), `${label} ${name} half`);
      pad.buttons[button] = idle();
      moved++;
      for (const [axis, index] of [['xaxis', xAxis], ['yaxis', yAxis]]) {
        if (index === undefined) continue;
        for (const kind of ['pressed', 'touched']) {
          const r = component.visualResponses[`${base}_${axis}_${kind}`];
          if (!r) { assert.ok(component.type === 'thumbstick' && kind === 'touched', `${label} ${name} ${axis} ${kind}`); continue; }
          const ends = {};
          for (const [end, input] of [['min', -1], ['max', 1]]) {
            pad.axes[index] = input;
            show(controller, scene);
            const node = scene.get(r.valueNodeName), target = scene.get(r[`${end}NodeName`]);
            assert.ok(close(node.position, target.position) && sameTurn(node.quaternion, target.quaternion), `${label} ${name} ${axis} ${kind} ${end}`);
            ends[end] = [target.position, target.quaternion];
          }
          // A thumbstick tilts; a touchpad does not tilt with the finger, its touch point travels.
          const differs = !close(ends.min[0], ends.max[0], 5e-4) || !sameTurn(ends.min[1], ends.max[1]);
          assert.equal(differs, component.type === 'thumbstick' || kind === 'touched', `${label} ${name} ${axis} ${kind}`);
          pad.axes[index] = 0;
          moved++;
        }
        assert.equal(state(others(name)), elsewhere, `${label}: ${name} ${axis} moved another control`);
      }
      if (component.touchPointNodeName) {
        // Shown while the surface is touched, at rest or not: the library takes that from the button's `touched`.
        pad.buttons[button] = {pressed: false, touched: true, value: 0};
        show(controller, scene);
        assert.equal(scene.get(component.touchPointNodeName).visible, true, `${label} ${name}`);
        pad.buttons[button] = idle();
      }
      show(controller, scene);
      assert.equal(scene.snapshot(), rest, `${label}: ${name} did not come back to rest`);
    }
  }
  // 105 presses (17 + 18 + 18 + 18 + 24 on the pads, 5 on each Sense), two axes of 12 thumbsticks, and two axes of
  // 4 touch surfaces twice over (the surface itself and its touch point).
  assert.equal(moved, 105 + 24 + 16);
});

withUpstream('profiles-own: the parts move the way the control does', () => {
  for (const h of hands) {
    const {pad, controller, scene, components} = rig(h), label = `${h.id} ${h.hand}`;
    // A point 20 mm up the stick, in the frame of what the innermost axis node carries.
    const tip = name => scene.place(`${components[name].rootNodeName}_mesh`, [0, 0.02, 0]);
    const set = change => { change(); show(controller, scene); };
    for (const [name, component] of Object.entries(components)) {
      const {button, xAxis, yAxis} = component.gamepadIndices, base = component.rootNodeName;
      if (component.type === 'thumbstick') {
        const rest = tip(name);
        set(() => { pad.axes[xAxis] = 1; });
        assert.ok(tip(name)[0] - rest[0] > 0.004, `${label} ${name}: right is +x`);
        set(() => { pad.axes[xAxis] = 0; pad.axes[yAxis] = -1; });
        assert.ok(tip(name)[2] - rest[2] < -0.004, `${label} ${name}: away is -z`);
        set(() => { pad.axes[yAxis] = 0; pad.buttons[button] = {pressed: true, touched: true, value: 1}; });
        assert.ok(tip(name)[1] < rest[1] - 0.0005, `${label} ${name}: a click goes down`);
        set(() => { pad.buttons[button] = idle(); });
      } else if (component.type === 'touchpad') {
        const point = () => scene.place(component.touchPointNodeName);
        set(() => { pad.buttons[button] = {pressed: false, touched: true, value: 0}; });
        const centre = point();
        set(() => { pad.axes[xAxis] = 1; });
        assert.ok(point()[0] - centre[0] > 0.01 && Math.abs(point()[2] - centre[2]) < 1e-6, `${label} ${name}: x is to the right`);
        set(() => { pad.axes[xAxis] = 0; pad.axes[yAxis] = 1; });
        assert.ok(point()[2] - centre[2] > 0.01 && Math.abs(point()[0] - centre[0]) < 1e-6, `${label} ${name}: y is towards the player`);
        // The point rides on the surface, also while it is clicked in.
        const high = point()[1];
        set(() => { pad.buttons[button] = {pressed: true, touched: true, value: 1}; });
        assert.ok(point()[1] < high - 0.0005, `${label} ${name}`);
        set(() => { pad.axes[yAxis] = 0; pad.buttons[button] = idle(); });
      } else if (component.type === 'trigger') {
        // Hinged at the top: a point below the hinge swings towards the body (pads) or the handle (Sense), which is +z.
        const below = () => scene.place(`${base}_mesh`, [0, -0.015, 0]), rest = below();
        set(() => { pad.buttons[button] = {pressed: true, touched: true, value: 1}; });
        assert.ok(below()[2] - rest[2] > 0.003, `${label} ${name}`);
        set(() => { pad.buttons[button] = idle(); });
      } else if (/^standard-(face|dpad|center)|share|quick|-button$/.test(name)) {
        // On the top face: down. (A Sense button is on a head that leans, so mostly down.)
        const top = () => scene.place(`${base}_mesh`), rest = top();
        set(() => { pad.buttons[button] = {pressed: true, touched: true, value: 1}; });
        assert.ok(top()[1] < rest[1] - 0.0008, `${label} ${name}`);
        set(() => { pad.buttons[button] = idle(); });
      } else if (/grip/.test(name)) {
        // Under the body: up into it.
        const face = () => scene.place(`${base}_mesh`), rest = face();
        set(() => { pad.buttons[button] = {pressed: true, touched: true, value: 1}; });
        assert.ok(face()[1] > rest[1] + 0.0008, `${label} ${name}`);
        set(() => { pad.buttons[button] = idle(); });
      } else assert.match(name, /shoulder|squeeze/, `${label}: ${name} has no direction check`);
    }
  }
  // Left and right of a pad are where the names say, and the two Sense hands mirror each other.
  for (const h of hands.filter(x => x.hand === 'none')) {
    const {scene, components} = rig(h);
    for (const name of Object.keys(components).filter(n => !/face|dpad/.test(n))) {
      const x = scene.place(components[name].rootNodeName)[0];
      if (/(^|-)left-|-left$/.test(name)) assert.ok(x < -0.005, `${h.id} ${name} is at x ${x}`);
      if (/(^|-)right-|-right$/.test(name)) assert.ok(x > 0.005, `${h.id} ${name} is at x ${x}`);
    }
    for (const group of ['standard_face', 'standard_dpad']) assert.ok(scene.place(`${group}_left`)[0] < scene.place(`${group}_right`)[0], h.id);
    assert.ok(scene.place('standard_left_trigger')[2] < scene.place('standard_face_bottom')[2], h.id);
    assert.ok(scene.place('standard_dpad_up')[2] < scene.place('standard_dpad_down')[2], h.id);
    assert.ok(scene.place('standard_face_top')[2] < scene.place('standard_face_bottom')[2], h.id);
  }
  const [left, right] = ['left', 'right'].map(hand => rig(hands.find(h => h.id === SENSE && h.hand === hand)).scene);
  for (const name of ['xr_standard_trigger', 'xr_standard_squeeze', 'xr_standard_thumbstick']) {
    const [a, b] = [left.place(name), right.place(name)];
    assert.ok(close([a[0], a[1], a[2]], [-b[0], b[1], b[2]], 1e-5), name);
  }
});

// ----- what the test page adds -----
const fixtureId = (name, vendor, product) => `${name} (page script) (STANDARD GAMEPAD Vendor: ${vendor} Product: ${product})`;
const padOf = (id, mapping, buttons, axes) => ({id, mapping, buttons: Array.from({length: buttons}, idle), axes: Array.from({length: axes}, () => 0)});

test('profiles-own: the test page\'s profile list for each pad names profiles that are here', () => {
  const cases = [
    [padOf(fixtureId('Wireless Controller', '054c', '05c4'), 'standard', 17, 4), ['sony-dualshock-4', 'generic-gamepad']],
    [padOf(fixtureId('DualSense Wireless Controller', '054c', '0ce6'), 'standard', 17, 4), ['sony-dualsense', 'generic-gamepad']],
    [padOf(fixtureId('DualSense Edge Wireless Controller', '054c', '0df2'), 'standard', 17, 4), ['sony-dualsense-edge', 'sony-dualsense', 'generic-gamepad']],
    [padOf(fixtureId('Xbox Wireless Controller', '045e', '0b13'), 'standard', 18, 4), ['microsoft-xbox', 'generic-gamepad']],
    [padOf(fixtureId('Steam Controller', '28de', '1302'), '', 19, 10), ['valve-steam-controller-2026', 'generic-gamepad']],
    [padOf(fixtureId('Steam Controller', '28de', '1302'), 'standard', 24, 4), ['valve-steam-controller-2026', 'generic-gamepad']],
    [padOf(fixtureId('Some Pad', '1234', '5678'), 'standard', 17, 4), ['generic-gamepad']],
    // No profile where the order of the buttons is not known: the page draws its own shape.
    [padOf(fixtureId('Some Pad', '1234', '5678'), '', 12, 6), []],
    [padOf(fixtureId('Wireless Controller', '054c', '05c4'), '', 14, 8), []],
    [padOf(fixtureId('Steam Controller', '28de', '1302'), '', 17, 4), []],
    [padOf(fixtureId('PS VR2 Sense Controller (L)', '054c', '0e45'), '', 17, 4), []],
  ];
  for (const [pad, expected] of cases) {
    assert.deepEqual(shapes.padProfiles(pad), expected, `${pad.id} "${pad.mapping}"`);
    for (const id of expected) assert.ok(registry.has(id), id);
    // The list is the profile's own: the id and then its fallbacks.
    if (expected.length) assert.deepEqual(expected.slice(1), registry.get(expected[0]).profile.fallbackProfileIds);
    // The first id with a model is what a library draws.
    if (expected.length) assert.ok(assets.has(expected.find(id => assets.has(id))));
  }
  assert.equal(['sony-dualsense-edge', 'sony-dualsense', 'generic-gamepad'].find(id => assets.has(id)), 'sony-dualsense');
});

withUpstream('profiles-own: the test page\'s view of a pad puts each control where its profile has it', () => {
  const states = (id, pad, touches) => {
    const view = shapes.profileView(pad, touches), profile = builtProfile(id);
    const controller = new MotionController({handedness: 'none', profiles: [id], gamepad: view}, profile, '');
    return {view, data: Object.fromEntries(controller.data.map(c => [c.id, c]))};
  };
  // A DualShock 4 as Android gives it: 17 buttons, 4 axes, the contact in `touches`.
  const ds4 = padOf(fixtureId('Wireless Controller', '054c', '05c4'), 'standard', 17, 4);
  ds4.buttons[1] = {pressed: true, touched: true, value: 1};
  ds4.axes[2] = 0.5;
  let seen = states('sony-dualshock-4', ds4, [{touchId: 0, surfaceId: 0, position: Float32Array.of(-0.5, 0.25)}]);
  assert.equal(seen.view.mapping, 'standard');
  assert.equal(seen.view.buttons.length, 18);
  assert.deepEqual(seen.view.axes, [0, 0, 0.5, 0, -0.5, 0.25]);
  assert.equal(seen.data['standard-face-right'].state, 'pressed');
  assert.equal(seen.data['standard-right-thumbstick'].xAxis, 0.5);
  assert.deepEqual([seen.data.touchpad.state, seen.data.touchpad.xAxis, seen.data.touchpad.yAxis], ['touched', -0.5, 0.25]);
  // No contact: at rest. A contact in the very middle is still a touch.
  seen = states('sony-dualshock-4', ds4, []);
  assert.deepEqual([seen.data.touchpad.state, seen.data.touchpad.xAxis], ['default', 0]);
  assert.equal(states('sony-dualshock-4', ds4, [{surfaceId: 0, position: [0, 0]}]).data.touchpad.state, 'touched');
  assert.equal(states('sony-dualshock-4', ds4, null).data.touchpad.state, 'default');
  // Desktop Chromium's layout: the click is button 17 already, and stays.
  const desktop = padOf(fixtureId('Wireless Controller', '054c', '05c4'), 'standard', 18, 4);
  desktop.buttons[17] = {pressed: true, touched: true, value: 1};
  assert.equal(states('sony-dualshock-4', desktop, null).data.touchpad.state, 'pressed');
  // The pad is not written to.
  assert.equal(ds4.buttons.length, 17);
  assert.equal(ds4.axes.length, 4);

  // An Xbox pad passes through, with its eighteenth button.
  const xbox = padOf(fixtureId('Xbox Wireless Controller', '045e', '0b13'), 'standard', 18, 4);
  xbox.buttons[17] = {pressed: true, touched: true, value: 1};
  seen = states('microsoft-xbox', xbox, null);
  assert.equal(seen.view.buttons.length, 18);
  assert.equal(seen.data['share-button'].state, 'pressed');

  // The Steam Controller in the lab's unmapped order: grips at 17 and 18, the pads at axes 6 to 9.
  const steam = padOf(fixtureId('Steam Controller', '28de', '1302'), '', 19, 10);
  steam.buttons[17] = {pressed: true, touched: true, value: 1};
  steam.axes[4] = 1;            // a trigger mirror: no place in the profile
  steam.axes[6] = 0.25; steam.axes[7] = -0.5; steam.axes[8] = 0.75;
  seen = states('valve-steam-controller-2026', steam, null);
  assert.deepEqual(seen.view.axes, [0, 0, 0, 0, 0.25, -0.5, 0.75, 0]);
  assert.deepEqual([seen.data['left-grip'].state, seen.data['right-grip'].state, seen.data['quick-access'].state], ['pressed', 'default', 'default']);
  assert.deepEqual([seen.data['left-touchpad'].state, seen.data['left-touchpad'].xAxis, seen.data['left-touchpad'].yAxis], ['touched', 0.25, -0.5]);
  assert.deepEqual([seen.data['right-touchpad'].state, seen.data['right-touchpad'].xAxis], ['touched', 0.75]);
  steam.buttons[18] = {pressed: true, touched: true, value: 1};
  assert.equal(states('valve-steam-controller-2026', steam, null).data['right-grip'].state, 'pressed');
  // The same device mapped, as desktop Chromium orders it: nothing moves, contacts come from `touches`.
  const mapped = padOf(fixtureId('Steam Controller', '28de', '1302'), 'standard', 24, 4);
  mapped.buttons[20] = {pressed: true, touched: true, value: 1};
  mapped.buttons[19] = {pressed: true, touched: true, value: 1};
  seen = states('valve-steam-controller-2026', mapped, [{surfaceId: 1, position: [0.5, 0.5]}]);
  assert.deepEqual([seen.data['left-grip'].state, seen.data['right-touchpad'].state, seen.data['right-touchpad'].xAxis, seen.data['left-touchpad'].state], ['pressed', 'pressed', 0.5, 'default']);
});

withUpstream('profiles-own: the staged tree is the one a library fetches', () => {
  const out = fs.mkdtempSync(path.join(os.tmpdir(), 'profiles-own-'));
  try {
    const done = build(out);
    assert.deepEqual([done.profiles, done.models], [6, 7]);
    // The list ends with a newline and the profiles do not, as the upstream tasks write them.
    const listText = fs.readFileSync(path.join(out, 'profiles/profilesList.json'), 'utf8');
    assert.equal(listText, JSON.stringify(profilesList(), null, 2) + '\n');
    const list = JSON.parse(listText);
    for (const [id, entry] of Object.entries(list)) {
      assert.equal(entry.path, `${id}/profile.json`);
      assert.equal(fs.readFileSync(path.join(out, 'profiles', entry.path), 'utf8'), JSON.stringify(builtProfile(id), null, 2));
      for (const layout of Object.values(builtProfile(id).layouts)) assert.ok(fs.readFileSync(path.join(out, 'profiles', id, layout.assetPath)).equals(fs.readFileSync(fileOf(`${id}/${layout.assetPath}`))));
    }
    assert.equal(done.bytes, hands.reduce((sum, h) => sum + h.bytes.length, 0));
  } finally {
    fs.rmSync(out, {recursive: true, force: true});
  }
});

test('profiles-own: staging and the page are wired to the staged tree', () => {
  const text = name => fs.readFileSync(path.join(here, name), 'utf8');
  // stage.mjs fetches every lock's files, the upstream build code among them, copies the pages, then imports
  // the build from here and calls it into the staged site, where the page looks for the tree. Each is a whole
  // line of the file, so a line commented out is not found.
  const stage = text('stage.mjs'), line = source => new RegExp('^' + source + '$', 'm').exec(stage)?.index ?? -1;
  const fetchedAt = line(String.raw`      const data = await pinned\(file\.url, file\.sha256, \`\$\{name\}: \$\{file\.to\}\`\);`);
  const copied = line(String.raw`  fs\.cpSync\(path\.join\(here, 'pages'\), path\.join\(site, 'pages'\), \{recursive: true\}\);`);
  const imported = line(String.raw`  const \{build\} = await import\('\./pages/profiles-own/tools/build\.mjs'\);`);
  const called = line(String.raw`  const own = build\(path\.join\(site, 'pages/profiles-own/dist'\)\);`);
  assert.ok(fetchedAt > 0 && copied > fetchedAt && imported > copied && called > imported, `stage.mjs: files fetched at ${fetchedAt}, pages copied at ${copied}, build imported at ${imported}, called at ${called}`);
  // The command the skipped tests name is one stage.mjs has, and the lock it names is there.
  assert.equal(FETCH, `node stage.mjs --fetch ${path.basename(LOCK, '.json')}`);
  assert.match(stage, /flags\.has\('--fetch'\)/);
  assert.match(text('.gitignore'), /^build\/$/m);
  assert.ok(CACHE.startsWith('build/'));
  // The page asks for the tree where staging builds it, and for three.js's files where the lock puts them.
  const page = text('pages/pad-profiles.js'), lock = JSON.parse(text('locks/three.json')).files;
  assert.match(page, /export const BASE = '\.\/profiles-own\/dist\/profiles';/);
  const factory = /from '\.\.\/(vendor\/three\/0\.188\.0\/examples\/jsm\/webxr\/XRControllerModelFactory\.js)'/.exec(page)[1];
  for (const to of [factory, ...['loaders/GLTFLoader.js', 'libs/motion-controllers.module.js', 'utils/BufferGeometryUtils.js', 'utils/SkeletonUtils.js'].map(n => `vendor/three/0.188.0/examples/jsm/${n}`)]) {
    const entry = lock.find(file => file.to === to);
    assert.ok(entry && /^[0-9a-f]{64}$/.test(entry.sha256) && entry.url.endsWith(to.replace('vendor/three/0.188.0/', 'three@0.188.0/')), to);
  }
  // Without ?models=profiles the page loads none of it: the only way in is the import() behind the parameter.
  const main = text('pages/pad-models.js'), statics = main.split('\n').filter(line => /^import /.test(line));
  assert.deepEqual(statics.map(line => /from '([^']+)'/.exec(line)[1]), ['three/webgpu', 'three/tsl', './pad-shapes.js']);
  assert.equal(main.split('pad-profiles.js').length - 1, 2);        // once in the head comment, once in the import()
  assert.match(main, /const wantProfiles = query\.get\('models'\) === 'profiles';/);
  assert.match(main, /if \(wantProfiles\) try \{\s+own = await \(await import\('\.\/pad-profiles\.js'\)\)/);
  assert.doesNotMatch(main, /profiles-own\/dist|examples\/jsm/);
});
