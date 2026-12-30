// SPDX-License-Identifier: MIT
// The files of webxr-input-profiles that the tools of this directory and the workloads' tests use: its schemas,
// three source files of its build, its motion-controllers library, and their licence files with the text of
// the licence one of them only names. None of them is kept in this repository. locks/input-profiles.json of
// the workloads names each one by repository, commit and path (or by published package and version), with its
// size and SHA-256, and stage.mjs fetches them into build/cache, where this file reads them. Every read is
// checked against the lock; other bytes are refused.
//
//   node stage.mjs --fetch input-profiles     in browser/pacific/workloads: fetch only these: 16 files, 46,218 bytes
//
// This file is run from the source directory, where the lock and the cache are three directories up. The copy
// that staging puts into the site with the other page files is not run.
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';

const workloads = path.resolve(path.dirname(new URL(import.meta.url).pathname), '../../..');
export const LOCK = 'locks/input-profiles.json', CACHE = 'build/cache';
export const FETCH = 'node stage.mjs --fetch input-profiles';
const sha = data => crypto.createHash('sha256').update(data).digest('hex');
// Where stage.mjs keeps a download: build/cache/<SHA-256 of its address>.
const cached = entry => path.join(workloads, CACHE, sha(Buffer.from(entry.url)));

export const lock = () => JSON.parse(fs.readFileSync(path.join(workloads, LOCK), 'utf8'));
// What a file is called here: its path in the repository, or its package's name and its path in the package.
// The one file of another repository has that repository's owner and name before its path.
export const nameOf = entry => entry.package ? `${entry.package}/${entry.path}`
  : entry.repository ? `${entry.repository.replace('https://github.com/', '')}/${entry.path}` : entry.path;

// A file that has not been fetched. The message is one line that names the command.
export class NotFetched extends Error {}
const absent = names => new NotFetched(`${names.length === 1 ? names[0] + ' is' : `${names.length} files of ${LOCK} are`} not in ${CACHE}: ` +
  `run "${FETCH}" in browser/pacific/workloads`);

// null when every file of the lock is in the cache, or the message that says how to fetch them.
export function missing() {
  const names = lock().files.filter(entry => !fs.existsSync(cached(entry))).map(nameOf);
  return names.length ? absent(names).message : null;
}

const read = new Map();
// The bytes of one file, by the name nameOf() gives it.
export function fetched(name) {
  if (read.has(name)) return read.get(name);
  const entry = lock().files.find(e => nameOf(e) === name);
  if (!entry) throw Error(`${LOCK} has no ${name}`);
  if (!fs.existsSync(cached(entry))) throw absent([name]);
  const data = fs.readFileSync(cached(entry));
  if (data.length !== entry.bytes || sha(data) !== entry.sha256)
    throw Error(`${name}: ${CACHE} holds ${data.length} bytes with SHA-256 ${sha(data)}, not the ${entry.bytes} bytes ${LOCK} pins. ` +
      `"${FETCH}" removes that copy and stops; run a second time, it fetches the file again`);
  read.set(name, data);
  return data;
}

// For a command of this directory: a file that is not fetched ends it with that one line, not with a trace.
export function orExplain(run) {
  try { return run(); } catch (error) {
    if (!(error instanceof NotFetched)) throw error;
    console.error(error.message);
    process.exit(2);
  }
}
