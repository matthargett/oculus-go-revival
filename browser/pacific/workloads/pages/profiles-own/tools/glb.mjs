// SPDX-License-Identifier: MIT
// Meshes from primitives and a binary glTF 2.0 writer, for models.mjs. No dependency and no input file: every
// vertex comes from the arithmetic below, so the same call gives the same bytes.
//
// A mesh is {p: [x, y, z, ...], n: [x, y, z, ...], i: [a, b, c, ...]}: positions in metres, unit normals,
// triangles. Axes as glTF has them: x to the right, y up, z towards the viewer.
//
//   lathe(profile, segments)      a profile of [radius, y] points turned about the y axis
//   extrude(outline, height, o)   a convex outline of [x, z] points raised along y, with an optional bevel
//   torus(R, r, segments, tube)   a ring in the xz plane
//   move(mesh, {at, turn, scale}) a copy, scaled, turned (x, then y, then z, radians) and moved
//   merge(meshes)                 one mesh of several
//   writeGlb({nodes, materials, generator})   the file, as a Buffer
const TAU = 2 * Math.PI;
const unit = (x, y, z) => { const l = Math.hypot(x, y, z) || 1; return [x / l, y / l, z / l]; };

// Triangles are wound so that their face normal agrees with the normals of their corners, whatever order the
// caller listed them in; a triangle without area is dropped, and so is a vertex that no triangle uses.
// Run on every mesh a primitive returns.
function wind(mesh) {
  const {p, n, i} = mesh, out = [];
  for (let t = 0; t < i.length; t += 3) {
    const [a, b, c] = [i[t], i[t + 1], i[t + 2]], at = k => [p[3 * k], p[3 * k + 1], p[3 * k + 2]];
    const [A, B, C] = [at(a), at(b), at(c)], u = [B[0] - A[0], B[1] - A[1], B[2] - A[2]], v = [C[0] - A[0], C[1] - A[1], C[2] - A[2]];
    const f = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]];
    if (Math.hypot(...f) < 1e-12) continue;
    const s = [a, b, c].reduce((sum, k) => sum + f[0] * n[3 * k] + f[1] * n[3 * k + 1] + f[2] * n[3 * k + 2], 0);
    out.push(a, ...(s >= 0 ? [b, c] : [c, b]));
  }
  // Vertices that agree in position (to 0.01 mm) and normal become one.
  const place = new Map(), kept = {p: [], n: [], i: []};
  for (const k of out) {
    const key = `${p[3 * k].toFixed(5)},${p[3 * k + 1].toFixed(5)},${p[3 * k + 2].toFixed(5)},${n[3 * k].toFixed(3)},${n[3 * k + 1].toFixed(3)},${n[3 * k + 2].toFixed(3)}`.replace(/-(0\.0+)(?=,|$)/g, '$1');
    if (!place.has(key)) { place.set(key, kept.p.length / 3); kept.p.push(p[3 * k], p[3 * k + 1], p[3 * k + 2]); kept.n.push(n[3 * k], n[3 * k + 1], n[3 * k + 2]); }
    kept.i.push(place.get(key));
  }
  // Joining vertices can close a sliver into a line.
  const tight = [];
  for (let t = 0; t < kept.i.length; t += 3) if (new Set(kept.i.slice(t, t + 3)).size === 3) tight.push(...kept.i.slice(t, t + 3));
  kept.i = tight;
  return kept;
}

// profile: [[radius, y], ...] from one end to the other. A point given twice makes a hard edge there. The
// normals are those of the profile's own slope, so a quarter circle gives a round shoulder.
export function lathe(profile, segments) {
  const m = {p: [], n: [], i: []}, rows = [];
  for (let k = 0; k < profile.length; k++) {
    const [r, y] = profile[k], prev = profile[k - 1], next = profile[k + 1];
    const same = (a, b) => a && b && Math.abs(a[0] - b[0]) < 1e-9 && Math.abs(a[1] - b[1]) < 1e-9;
    // The slope on the side of this point that is not the hard edge.
    const from = same(prev, profile[k]) || !prev ? profile[k] : prev, to = same(next, profile[k]) || !next ? profile[k] : next;
    let dr = to[0] - from[0], dy = to[1] - from[1];
    if (Math.hypot(dr, dy) < 1e-12) { dr = 0; dy = 1; }
    rows.push({r, y, nr: dy, ny: -dr});
  }
  // Which way is out: the profile may run up or down. Out is away from the axis at the widest point.
  const widest = rows.reduce((a, b) => (b.r > a.r ? b : a));
  const flip = widest.nr < 0 || (widest.nr === 0 && rows[0].ny * (rows[0].y - rows[rows.length - 1].y) < 0) ? -1 : 1;
  for (const row of rows) for (let s = 0; s <= segments; s++) {
    const a = TAU * s / segments, c = Math.cos(a), d = Math.sin(a);
    m.p.push(row.r * c, row.y, row.r * d);
    m.n.push(...unit(flip * row.nr * c, flip * row.ny, flip * row.nr * d));
  }
  const w = segments + 1;
  for (let k = 0; k + 1 < rows.length; k++) for (let s = 0; s < segments; s++) {
    const a = k * w + s, b = a + 1, c = a + w, d = c + 1;
    m.i.push(a, c, b, b, c, d);
  }
  return wind(m);
}

// Profiles for lathe().
export const profiles = {
  // A disc with a rounded rim: flat faces at +-height/2, the rim's two edges rounded by `round`.
  puck(radius, height, round = 0, steps = 3) {
    const h = height / 2, out = [[0, h], [radius - round, h]];
    if (round > 0) {
      for (let k = 0; k <= steps; k++) { const a = Math.PI / 2 * k / steps; out.push([radius - round + round * Math.sin(a), h - round + round * Math.cos(a)]); }
      for (let k = 0; k <= steps; k++) { const a = Math.PI / 2 * k / steps; out.push([radius - round + round * Math.cos(a), -h + round - round * Math.sin(a)]); }
    } else out.push([radius, h], [radius, h], [radius, -h], [radius, -h]);
    out.push([radius - round, -h], [0, -h]);
    return out;
  },
  // A rod along y with half spheres at its ends; `length` is the straight part.
  capsule(radius, length, steps = 4) {
    const out = [];
    for (let k = 0; k <= steps; k++) { const a = Math.PI / 2 * k / steps; out.push([radius * Math.sin(a), length / 2 + radius * Math.cos(a)]); }
    for (let k = 0; k <= steps; k++) { const a = Math.PI / 2 * k / steps; out.push([radius * Math.cos(a), -length / 2 - radius * Math.sin(a)]); }
    return out;
  },
  ball(radius, steps = 6) {
    return Array.from({length: steps + 1}, (_, k) => { const a = Math.PI * k / steps; return [radius * Math.sin(a), radius * Math.cos(a)]; });
  },
};

// Outlines for extrude(), counter-clockwise or clockwise, it does not matter.
export const outlines = {
  // A convex polygon with every corner rounded by `radius` in `steps` pieces.
  round(points, radius, steps = 4) {
    const out = [], count = points.length;
    for (let k = 0; k < count; k++) {
      const p = points[k], a = points[(k + count - 1) % count], b = points[(k + 1) % count];
      const u = unit(a[0] - p[0], 0, a[1] - p[1]), v = unit(b[0] - p[0], 0, b[1] - p[1]);
      const half = Math.acos(Math.max(-1, Math.min(1, u[0] * v[0] + u[2] * v[2]))) / 2, cut = radius / Math.tan(half);
      const mid = unit(u[0] + v[0], 0, u[2] + v[2]), centre = [p[0] + mid[0] * radius / Math.sin(half), p[1] + mid[2] * radius / Math.sin(half)];
      const start = [p[0] + u[0] * cut, p[1] + u[2] * cut], end = [p[0] + v[0] * cut, p[1] + v[2] * cut];
      const a0 = Math.atan2(start[1] - centre[1], start[0] - centre[0]);
      let sweep = Math.atan2(end[1] - centre[1], end[0] - centre[0]) - a0;
      if (sweep > Math.PI) sweep -= TAU;
      if (sweep < -Math.PI) sweep += TAU;
      for (let s = 0; s <= steps; s++) out.push([centre[0] + radius * Math.cos(a0 + sweep * s / steps), centre[1] + radius * Math.sin(a0 + sweep * s / steps)]);
    }
    return out;
  },
  box(width, depth, radius = 0, steps = 4) {
    const w = width / 2, d = depth / 2, corners = [[-w, -d], [w, -d], [w, d], [-w, d]];
    return radius > 0 ? outlines.round(corners, radius, steps) : corners;
  },
  oval(rx, rz, count = 20) {
    return Array.from({length: count}, (_, k) => [rx * Math.cos(TAU * k / count), rz * Math.sin(TAU * k / count)]);
  },
};

// outline: a convex polygon of [x, z]. The solid stands from -height/2 to +height/2. o.bevel cuts the top and
// bottom edges back by that much; o.hard (radians, default 0.6) is the turn at an outline point from which
// the two walls there get normals of their own.
export function extrude(outline, height, o = {}) {
  const bevel = o.bevel ?? 0, hard = o.hard ?? 0.6, h = height / 2, count = outline.length, m = {p: [], n: [], i: []};
  const centre = outline.reduce((s, q) => [s[0] + q[0] / count, s[1] + q[1] / count], [0, 0]);
  // The outward normal of the wall from point k to point k + 1.
  const wall = k => {
    const a = outline[k], b = outline[(k + 1) % count], n = unit(b[1] - a[1], 0, a[0] - b[0]);
    const out = (a[0] + b[0]) / 2 - centre[0], outZ = (a[1] + b[1]) / 2 - centre[1];
    return n[0] * out + n[2] * outZ >= 0 ? n : [-n[0], 0, -n[2]];
  };
  const walls = outline.map((_, k) => wall(k));
  // Per outline point: its normal towards the wall before it and towards the wall after it. One and the same
  // where the outline turns gently.
  const sides = outline.map((_, k) => {
    const before = walls[(k + count - 1) % count], after = walls[k];
    const turn = Math.acos(Math.max(-1, Math.min(1, before[0] * after[0] + before[2] * after[2])));
    const mean = unit(before[0] + after[0], 0, before[2] + after[2]);
    return turn < hard ? [mean, mean] : [before, after];
  });
  // The outline moved inwards by d, for the bevel's upper edge: each point along the mean of its two normals.
  const inset = d => outline.map((q, k) => {
    const mean = unit(sides[k][0][0] + sides[k][1][0], 0, sides[k][0][2] + sides[k][1][2]);
    return [q[0] - mean[0] * d, q[1] - mean[2] * d];
  });
  const ring = (points, y, normal) => {
    // Two vertices per outline point: one for the wall before it, one for the wall after it.
    const first = m.p.length / 3;
    points.forEach((q, k) => { for (const side of [0, 1]) { m.p.push(q[0], y, q[1]); m.n.push(...normal(k, side)); } });
    return first;
  };
  const band = (lower, upper) => {
    for (let k = 0; k < count; k++) {
      const next = (k + 1) % count, a = lower + 2 * k + 1, b = lower + 2 * next, c = upper + 2 * k + 1, d = upper + 2 * next;
      m.i.push(a, b, c, b, d, c);
    }
  };
  const lean = (k, side, up) => unit(sides[k][side][0], up, sides[k][side][2]);
  band(ring(outline, -h + bevel, (k, side) => sides[k][side]), ring(outline, h - bevel, (k, side) => sides[k][side]));
  const top = bevel > 0 ? inset(bevel) : outline;
  if (bevel > 0) {
    band(ring(outline, h - bevel, (k, side) => lean(k, side, 1)), ring(top, h, (k, side) => lean(k, side, 1)));
    band(ring(top, -h, (k, side) => lean(k, side, -1)), ring(outline, -h + bevel, (k, side) => lean(k, side, -1)));
  }
  for (const [y, up] of [[h, 1], [-h, -1]]) {
    const first = m.p.length / 3;
    for (const q of top) { m.p.push(q[0], y, q[1]); m.n.push(0, up, 0); }
    for (let k = 1; k + 1 < count; k++) m.i.push(first, first + k, first + k + 1);
  }
  return wind(m);
}

// A ring of radius R in the xz plane, its tube of radius r. `arc` (radians, from the +x axis towards +z)
// makes an open ring with flat ends left open.
export function torus(R, r, segments, tube, arc = TAU) {
  const m = {p: [], n: [], i: []}, w = tube + 1;
  for (let s = 0; s <= segments; s++) for (let t = 0; t <= tube; t++) {
    const a = arc * s / segments, b = TAU * t / tube, c = Math.cos(a), d = Math.sin(a);
    m.p.push((R + r * Math.cos(b)) * c, r * Math.sin(b), (R + r * Math.cos(b)) * d);
    m.n.push(...unit(Math.cos(b) * c, Math.sin(b), Math.cos(b) * d));
  }
  for (let s = 0; s < segments; s++) for (let t = 0; t < tube; t++) {
    const a = s * w + t, b = a + 1, c = a + w, d = c + 1;
    m.i.push(a, b, c, b, d, c);
  }
  return wind(m);
}

// Rotation by x, then y, then z, as a 3x3 matrix in rows; and the same as a quaternion [x, y, z, w].
export function matrixOf([x = 0, y = 0, z = 0] = []) {
  const [a, b, c, d, e, f] = [Math.cos(x), Math.sin(x), Math.cos(y), Math.sin(y), Math.cos(z), Math.sin(z)];
  // Rz * Ry * Rx
  return [[e * c, e * d * b - f * a, e * d * a + f * b], [f * c, f * d * b + e * a, f * d * a - e * b], [-d, c * b, c * a]];
}
export function quaternionOf(turn) {
  const m = matrixOf(turn), trace = m[0][0] + m[1][1] + m[2][2];
  let q;
  if (trace > 0) { const s = 2 * Math.sqrt(trace + 1); q = [(m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s, s / 4]; }
  else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) { const s = 2 * Math.sqrt(1 + m[0][0] - m[1][1] - m[2][2]); q = [s / 4, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s, (m[2][1] - m[1][2]) / s]; }
  else if (m[1][1] > m[2][2]) { const s = 2 * Math.sqrt(1 + m[1][1] - m[0][0] - m[2][2]); q = [(m[0][1] + m[1][0]) / s, s / 4, (m[1][2] + m[2][1]) / s, (m[0][2] - m[2][0]) / s]; }
  else { const s = 2 * Math.sqrt(1 + m[2][2] - m[0][0] - m[1][1]); q = [(m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, s / 4, (m[1][0] - m[0][1]) / s]; }
  return q[3] < 0 ? q.map(v => -v) : q;
}
export function move(mesh, {at = [0, 0, 0], turn = [0, 0, 0], scale = [1, 1, 1]} = {}) {
  const r = matrixOf(turn), p = [], n = [], mirror = scale[0] * scale[1] * scale[2] < 0;
  for (let k = 0; k < mesh.p.length; k += 3) {
    const v = [mesh.p[k] * scale[0], mesh.p[k + 1] * scale[1], mesh.p[k + 2] * scale[2]];
    // A normal goes with the inverse scale, then is made a unit again.
    const w = unit(mesh.n[k] / scale[0], mesh.n[k + 1] / scale[1], mesh.n[k + 2] / scale[2]);
    for (let row = 0; row < 3; row++) {
      p.push(r[row][0] * v[0] + r[row][1] * v[1] + r[row][2] * v[2] + at[row]);
      n.push(r[row][0] * w[0] + r[row][1] * w[1] + r[row][2] * w[2]);
    }
  }
  return mirror ? wind({p, n, i: [...mesh.i]}) : {p, n, i: [...mesh.i]};
}
export function merge(meshes) {
  const out = {p: [], n: [], i: []};
  for (const mesh of meshes) {
    const first = out.p.length / 3;
    out.p.push(...mesh.p); out.n.push(...mesh.n);
    for (const k of mesh.i) out.i.push(first + k);
  }
  return out;
}

// 0xrrggbb, as glTF wants a base colour: linear, with alpha.
export function colour(hex) {
  const linear = v => { const c = v / 255; return +(c <= 0.04045 ? c / 12.92 : ((c + 0.055) / 1.055) ** 2.4).toFixed(5); };
  return [linear(hex >> 16 & 255), linear(hex >> 8 & 255), linear(hex & 255), 1];
}

// nodes: a tree of {name, at?, turn? (x, y, z radians) or rotation? ([x, y, z, w]), mesh?: {p, n, i}, material?:
// name, children?}. materials: {name: {colour: 0xrrggbb, glow?: 0xrrggbb, rough?: number}}.
// Positions are kept to 0.01 mm and node transforms to six decimals, so that a last-bit difference in a sine
// between two machines does not reach the file. Equal vertex or index data is stored once.
export function writeGlb({nodes, materials, generator}) {
  const json = {asset: {version: '2.0', generator}, scene: 0, scenes: [{nodes: []}], nodes: [], meshes: [], materials: [], accessors: [], bufferViews: [], buffers: [{byteLength: 0}]};
  const chunks = [], stored = new Map(), names = new Set();
  let length = 0;
  const round = (v, digits) => { const r = +v.toFixed(digits); return Object.is(r, -0) ? 0 : r; };
  // A material is written when the first mesh uses it, so one that nothing uses is not in the file.
  const materialIndex = new Map();
  const materialOf = name => {
    const m = materials[name];
    if (!m) throw Error(`no material ${name}`);
    if (!materialIndex.has(name)) {
      materialIndex.set(name, json.materials.length);
      json.materials.push({name, pbrMetallicRoughness: {baseColorFactor: colour(m.colour), metallicFactor: 0, roughnessFactor: m.rough ?? 0.7},
        ...(m.glow === undefined ? {} : {emissiveFactor: colour(m.glow).slice(0, 3)})});
    }
    return materialIndex.get(name);
  };
  const accessor = (kind, bytes, target, fields) => {
    const key = `${kind}:${bytes.toString('base64')}`;
    if (stored.has(key)) return stored.get(key);
    json.bufferViews.push({buffer: 0, byteOffset: length, byteLength: bytes.length, target});
    chunks.push(bytes);
    length += bytes.length;
    const pad = (4 - length % 4) % 4;
    if (pad) { chunks.push(Buffer.alloc(pad)); length += pad; }
    json.accessors.push({bufferView: json.bufferViews.length - 1, ...fields});
    stored.set(key, json.accessors.length - 1);
    return json.accessors.length - 1;
  };
  const meshOf = (mesh, material) => {
    const count = mesh.p.length / 3;
    if (!count || count > 65535 || mesh.n.length !== mesh.p.length || mesh.i.length % 3) throw Error('bad mesh');
    const p = Float32Array.from(mesh.p, v => round(v, 5)), n = Float32Array.from(mesh.n, v => round(v, 4));
    const min = [Infinity, Infinity, Infinity], max = [-Infinity, -Infinity, -Infinity];
    for (let k = 0; k < p.length; k++) { min[k % 3] = Math.min(min[k % 3], p[k]); max[k % 3] = Math.max(max[k % 3], p[k]); }
    const position = accessor('position', Buffer.from(p.buffer), 34962, {componentType: 5126, count, type: 'VEC3', min, max});
    const normal = accessor('normal', Buffer.from(n.buffer), 34962, {componentType: 5126, count, type: 'VEC3'});
    const indices = accessor('indices', Buffer.from(Uint16Array.from(mesh.i).buffer), 34963, {componentType: 5123, count: mesh.i.length, type: 'SCALAR'});
    const primitive = {attributes: {POSITION: position, NORMAL: normal}, indices, material: materialOf(material)};
    const key = JSON.stringify(primitive), found = json.meshes.findIndex(m => JSON.stringify(m.primitives[0]) === key);
    if (found >= 0) return found;
    json.meshes.push({primitives: [primitive]});
    return json.meshes.length - 1;
  };
  const add = node => {
    if (!node.name || names.has(node.name)) throw Error(`node name ${node.name} is missing or used twice`);
    names.add(node.name);
    const index = json.nodes.length, entry = {name: node.name};
    json.nodes.push(entry);
    const at = (node.at ?? [0, 0, 0]).map(v => round(v, 6)), q = (node.rotation ?? quaternionOf(node.turn ?? [0, 0, 0])).map(v => round(v, 6));
    if (at.some(v => v !== 0)) entry.translation = at;
    if (q[0] !== 0 || q[1] !== 0 || q[2] !== 0) entry.rotation = q;
    if (node.mesh) entry.mesh = meshOf(node.mesh, node.material);
    if (node.children?.length) entry.children = node.children.map(add);
    return index;
  };
  json.scenes[0].nodes = nodes.map(add);
  json.buffers[0].byteLength = length;
  let text = Buffer.from(JSON.stringify(json));
  if (text.length % 4) text = Buffer.concat([text, Buffer.alloc(4 - text.length % 4, 0x20)]);
  const bin = Buffer.concat(chunks), header = Buffer.alloc(12), jsonHead = Buffer.alloc(8), binHead = Buffer.alloc(8);
  header.writeUInt32LE(0x46546c67, 0); header.writeUInt32LE(2, 4); header.writeUInt32LE(12 + 8 + text.length + 8 + bin.length, 8);
  jsonHead.writeUInt32LE(text.length, 0); jsonHead.writeUInt32LE(0x4e4f534a, 4);
  binHead.writeUInt32LE(bin.length, 0); binHead.writeUInt32LE(0x004e4942, 4);
  return Buffer.concat([header, jsonHead, text, binHead, bin]);
}

// The JSON part and the binary part of a binary glTF file, with the checks a reader has to make first.
export function readGlb(buffer) {
  if (buffer.length < 20 || buffer.readUInt32LE(0) !== 0x46546c67) throw Error('not a binary glTF file');
  if (buffer.readUInt32LE(4) !== 2) throw Error(`binary glTF version ${buffer.readUInt32LE(4)}`);
  if (buffer.readUInt32LE(8) !== buffer.length) throw Error('the length in the header is not the length of the file');
  const jsonLength = buffer.readUInt32LE(12);
  if (buffer.readUInt32LE(16) !== 0x4e4f534a || jsonLength % 4 || 20 + jsonLength > buffer.length) throw Error('the first chunk is not JSON');
  const json = JSON.parse(buffer.subarray(20, 20 + jsonLength).toString('utf8'));
  let bin = Buffer.alloc(0);
  if (20 + jsonLength < buffer.length) {
    const binLength = buffer.readUInt32LE(20 + jsonLength);
    if (buffer.readUInt32LE(24 + jsonLength) !== 0x004e4942 || 28 + jsonLength + binLength !== buffer.length) throw Error('the second chunk is not the binary buffer');
    bin = buffer.subarray(28 + jsonLength);
  }
  return {json, bin};
}
