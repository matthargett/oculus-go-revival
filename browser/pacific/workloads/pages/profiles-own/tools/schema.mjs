// SPDX-License-Identifier: MIT
// A JSON Schema checker for the schemas of webxr-input-profiles, so that the tests need no package. It knows
// the keywords those eight files use (draft-07): type, enum, pattern, required, properties, patternProperties,
// additionalProperties, minProperties, dependencies, items, minItems, uniqueItems, oneOf, not, if/then/else
// and $ref to another file's $id or to a definition inside one. A keyword it does not know stops it, with one
// exception that is upstream's: a key that is no keyword at all is skipped, as the validator the upstream
// build uses (ajv 6 with its defaults) skips it. That matters for one line, see README.md: the registry's
// layout schema says "#ref" where it means "$ref".
//
//   const check = validator([schema, ...]);        every schema with its $id
//   check(mainSchema, value)  ->  []  or  [{at: '/layouts/none/gamepad/mapping', keyword: 'enum', schema: $id}, ...]
const ANNOTATIONS = new Set(['$schema', '$id', 'description', 'definitions', 'title', '$comment', 'default', 'examples']);
const KNOWN = new Set(['type', 'enum', 'pattern', 'required', 'properties', 'patternProperties', 'additionalProperties', 'minProperties', 'dependencies',
  'items', 'minItems', 'uniqueItems', 'oneOf', 'not', 'if', 'then', 'else', '$ref']);
// Every keyword of draft-07 that is not handled here: meeting one is an error, not a pass.
const UNHANDLED = new Set(['allOf', 'anyOf', 'const', 'contains', 'additionalItems', 'maxItems', 'maxProperties', 'propertyNames', 'minLength', 'maxLength',
  'minimum', 'maximum', 'exclusiveMinimum', 'exclusiveMaximum', 'multipleOf', 'format', 'contentMediaType', 'contentEncoding']);
const typeOf = v => v === null ? 'null' : Array.isArray(v) ? 'array' : Number.isInteger(v) ? 'integer' : typeof v;
const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);

export function validator(schemas) {
  const byId = new Map(schemas.map(s => [s.$id, s]));
  if ([...byId.keys()].some(id => typeof id !== 'string')) throw Error('a schema has no $id');
  const skipped = new Set();
  // base: the $id of the file a schema is in. A reference is another file beside it, optionally with a pointer.
  const resolve = (ref, base) => {
    const [file, pointer = ''] = ref.split('#'), id = file ? new URL(file, base).href : base;
    let at = byId.get(id);
    if (!at) throw Error(`no schema ${id}`);
    for (const part of pointer.split('/').filter(Boolean)) { at = at[part]; if (at === undefined) throw Error(`no ${ref}`); }
    return {schema: at, base: id};
  };
  function run(schema, value, base, at, errors) {
    if (schema === true) return;
    if (schema === false) { errors.push({at, keyword: 'false', schema: base}); return; }
    const bad = keyword => errors.push({at, keyword, schema: base}), type = typeOf(value);
    for (const key of Object.keys(schema)) {
      if (UNHANDLED.has(key)) throw Error(`${base}: the keyword ${key} is not handled`);
      if (!KNOWN.has(key) && !ANNOTATIONS.has(key)) skipped.add(`${base} ${key}`);
    }
    if (schema.$ref !== undefined) { const to = resolve(schema.$ref, base); run(to.schema, value, to.base, at, errors); return; }   // draft-07: nothing beside $ref counts
    if (schema.type !== undefined && ![].concat(schema.type).some(t => t === type || (t === 'number' && type === 'integer'))) bad('type');
    if (schema.enum && !schema.enum.some(e => same(e, value))) bad('enum');
    if (schema.pattern !== undefined && type === 'string' && !new RegExp(schema.pattern).test(value)) bad('pattern');
    const passes = s => { const e = []; run(s, value, base, at, e); return e.length === 0; };
    if (schema.oneOf && schema.oneOf.filter(passes).length !== 1) bad('oneOf');
    if (schema.not !== undefined && passes(schema.not)) bad('not');
    if (schema.if !== undefined) { const branch = passes(schema.if) ? schema.then : schema.else; if (branch !== undefined) run(branch, value, base, at, errors); }
    if (type === 'object') {
      const keys = Object.keys(value);
      for (const name of schema.required ?? []) if (!(name in value)) errors.push({at: `${at}/${name}`, keyword: 'required', schema: base});
      if (schema.minProperties !== undefined && keys.length < schema.minProperties) bad('minProperties');
      for (const key of keys) {
        let covered = false;
        if (schema.properties && key in schema.properties) { covered = true; run(schema.properties[key], value[key], base, `${at}/${key}`, errors); }
        for (const [pattern, s] of Object.entries(schema.patternProperties ?? {})) if (new RegExp(pattern).test(key)) { covered = true; run(s, value[key], base, `${at}/${key}`, errors); }
        if (!covered && schema.additionalProperties !== undefined) {
          if (schema.additionalProperties === false) errors.push({at: `${at}/${key}`, keyword: 'additionalProperties', schema: base});
          else run(schema.additionalProperties, value[key], base, `${at}/${key}`, errors);
        }
      }
      for (const [key, dependency] of Object.entries(schema.dependencies ?? {})) if (key in value) {
        if (Array.isArray(dependency)) { for (const name of dependency) if (!(name in value)) errors.push({at: `${at}/${name}`, keyword: 'dependencies', schema: base}); }
        else run(dependency, value, base, at, errors);
      }
    }
    if (type === 'array') {
      if (schema.minItems !== undefined && value.length < schema.minItems) bad('minItems');
      if (schema.uniqueItems && value.some((v, i) => value.findIndex(w => same(v, w)) !== i)) bad('uniqueItems');
      if (schema.items !== undefined) {
        if (Array.isArray(schema.items)) throw Error(`${base}: items as a list is not handled`);
        value.forEach((v, i) => run(schema.items, v, base, `${at}/${i}`, errors));
      }
    }
  }
  const check = (main, value) => { const errors = []; run(main, value, main.$id, '', errors); return errors; };
  // 'schema $id key' for every key that was met and is no keyword: what a validator with defaults passes over.
  check.skipped = skipped;
  return check;
}
