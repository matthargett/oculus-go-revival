// SPDX-License-Identifier: MIT
// What the asset package's build does with a registry profile and an asset profile, for the profiles of this
// directory: dist/profiles/profilesList.json, dist/profiles/<id>/profile.json and the model files beside it,
// which is the tree a page hands to the motion-controllers library. The merge itself is the upstream code,
// unchanged (expandRegistryProfile.js and buildAssetProfile.js of the assets package,
// validateRegistryProfile.js of the registry package). Those three files are not kept here: upstream.mjs
// reads them from the workloads' download cache, checked against locks/input-profiles.json. This file is
// only the walk over the directories that the upstream gulp tasks do
// (packages/assets/gulpTasks/buildProfilesTask.js, writeProfilesListTask.js and the copyAssets task of its
// gulpfile.js, read at the commit that lock names).
//
//   node tools/build.mjs <destination>     writes <destination>/profiles
//
// stage.mjs of the workloads fetches the upstream files with its other downloads, then imports this file from
// the source directory and calls build() from here into the staged site
// (build/site/pages/profiles-own/dist); nothing built is committed. Without the upstream files the command
// above stops with one line that names the command that fetches them.
import fs from 'node:fs';
import path from 'node:path';
import {fetched, orExplain} from './upstream.mjs';

export const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
const json = file => JSON.parse(fs.readFileSync(file, 'utf8'));
// The upstream files are CommonJS modules without a require() of their own. They are used byte for byte as
// fetched, and a package.json above this directory declares its .js files ES modules, so they are evaluated
// here as what they are. One that gains a dependency fails loudly.
function commonJs(name) {
  const module = {exports: {}};
  new Function('module', 'exports', 'require', fetched(name).toString('utf8'))(module, module.exports, wanted => { throw Error(`${name} asks for ${wanted}`); });
  return module.exports;
}
// The three upstream functions, read when first asked for: what this file does with the profiles alone
// (registryProfiles, assetProfiles) needs no upstream file.
let code;
export const upstream = () => code ??= {
  validateRegistryProfile: commonJs('packages/registry/src/validateRegistryProfile.js'),
  expandRegistryProfile: commonJs('packages/assets/src/expandRegistryProfile.js'),
  buildAssetProfile: commonJs('packages/assets/src/buildAssetProfile.js'),
};

// id -> {id, vendor, file, profile}: packages/registry/profiles/<vendor>/<id>.json
export function registryProfiles(base = root) {
  const dir = path.join(base, 'packages/registry/profiles'), found = new Map();
  for (const vendor of fs.readdirSync(dir).sort()) for (const name of fs.readdirSync(path.join(dir, vendor)).sort()) {
    if (!name.endsWith('.json')) continue;
    const file = path.join(dir, vendor, name);
    found.set(name.slice(0, -5), {id: name.slice(0, -5), vendor, file, profile: json(file)});
  }
  return found;
}
// id -> {id, dir, info, models}: packages/assets/profiles/<id>/profile.json and the .glb files beside it
export function assetProfiles(base = root) {
  const dir = path.join(base, 'packages/assets/profiles'), found = new Map();
  for (const id of fs.readdirSync(dir).sort()) {
    const at = path.join(dir, id);
    if (!fs.existsSync(path.join(at, 'profile.json'))) continue;
    found.set(id, {id, dir: at, info: json(path.join(at, 'profile.json')), models: fs.readdirSync(at).filter(n => n.endsWith('.glb')).sort()});
  }
  return found;
}
// The merged profile.json of one asset, as the upstream build writes it.
export function builtProfile(id, base = root) {
  const registry = registryProfiles(base).get(id), asset = assetProfiles(base).get(id);
  if (!registry || !asset) throw Error(`${id}: ${registry ? 'no asset profile' : 'no registry profile'}`);
  // The upstream task looks the registry file up as profiles/<first part of the id>/<id>.json.
  if (registry.vendor !== id.split('-', 1)[0]) throw Error(`${id}: the registry file is under ${registry.vendor}/`);
  const {validateRegistryProfile, expandRegistryProfile, buildAssetProfile} = upstream();
  validateRegistryProfile(registry.profile);
  return buildAssetProfile(asset.info, expandRegistryProfile(registry.profile));
}
// profilesList.json of the asset package: every asset by id, and its deprecated ids.
export function profilesList(base = root) {
  const list = {}, registry = registryProfiles(base);
  for (const id of assetProfiles(base).keys()) {
    list[id] = {path: `${id}/profile.json`};
    for (const old of registry.get(id)?.profile.deprecatedProfileIds ?? []) list[old] = {path: `${id}/profile.json`, deprecated: true};
  }
  return list;
}
export function build(destination, base = root) {
  const out = path.join(destination, 'profiles'), done = {profiles: 0, models: 0, bytes: 0};
  upstream();            // without the upstream code this stops here, before anything is removed
  fs.rmSync(out, {recursive: true, force: true});
  fs.mkdirSync(out, {recursive: true});
  for (const asset of assetProfiles(base).values()) {
    const profile = builtProfile(asset.id, base);
    fs.mkdirSync(path.join(out, asset.id));
    fs.writeFileSync(path.join(out, asset.id, 'profile.json'), JSON.stringify(profile, null, 2));
    for (const layout of Object.values(profile.layouts))
      if (!asset.models.includes(layout.assetPath)) throw Error(`${asset.id}: no model ${layout.assetPath}`);
    for (const model of asset.models) {
      fs.copyFileSync(path.join(asset.dir, model), path.join(out, asset.id, model));
      done.models++;
      done.bytes += fs.statSync(path.join(asset.dir, model)).size;
    }
    done.profiles++;
  }
  // The upstream task writes the list with fs-extra's outputJson, which ends the file with a newline; the
  // profile.json files it writes with JSON.stringify alone, which does not.
  fs.writeFileSync(path.join(out, 'profilesList.json'), JSON.stringify(profilesList(base), null, 2) + '\n');
  return done;
}

if (import.meta.url === `file://${process.argv[1]}`) {
  if (!process.argv[2]) throw Error('usage: node tools/build.mjs <destination>   (a directory outside the repository)');
  const destination = path.resolve(process.argv[2]), done = orExplain(() => build(destination));
  console.log(`built ${done.profiles} profiles with ${done.models} models, ${done.bytes} bytes of models, in ${destination}`);
}
