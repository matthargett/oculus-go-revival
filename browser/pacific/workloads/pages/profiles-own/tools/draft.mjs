// SPDX-License-Identifier: MIT
// The draft gamepad schema: the registry's own, as fetched, with the change of ../draft/gamepad.schema.change.json
// applied. It is made when it is asked for and is not written anywhere: this repository keeps the change,
// one JSON Patch operation, and no copy of the schema with or without it.
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import {fetched} from './upstream.mjs';

const file = path.resolve(path.dirname(new URL(import.meta.url).pathname), '../draft/gamepad.schema.change.json');
export const change = () => JSON.parse(fs.readFileSync(file, 'utf8'));

// One operation of RFC 6902 on a parsed document. The one kind the change needs is handled, "add" at the end
// of a list (a pointer that ends in "/-"); any other stops here.
export function apply(document, {op, path: pointer, value}) {
  const parts = pointer.split('/').slice(1).map(part => part.replaceAll('~1', '/').replaceAll('~0', '~'));
  if (op !== 'add' || parts.pop() !== '-') throw Error(`${op} ${pointer} is not handled`);
  let at = document;
  for (const part of parts) {
    if (at === null || typeof at !== 'object' || !Object.hasOwn(at, part)) throw Error(`nothing at ${pointer}`);
    at = at[part];
  }
  if (!Array.isArray(at)) throw Error(`${pointer}: not a list`);
  at.push(structuredClone(value));
}

// The changed schema, parsed. The upstream bytes must be the ones the change was written for.
export function draftGamepadSchema() {
  const {file: name, sha256, patch} = change(), bytes = fetched(name);
  if (crypto.createHash('sha256').update(bytes).digest('hex') !== sha256) throw Error(`${name} is not the file the change was written for`);
  const schema = JSON.parse(bytes.toString('utf8'));
  for (const operation of patch) apply(schema, operation);
  return schema;
}
