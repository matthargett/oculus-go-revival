// SPDX-License-Identifier: BSD-3-Clause
// Static loopback server for the staged workload site. No directory listings,
// no paths outside the root, GET and HEAD only.
import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';

const types = {'.html': 'text/html; charset=utf-8', '.js': 'text/javascript', '.mjs': 'text/javascript',
  '.json': 'application/json', '.wasm': 'application/wasm', '.glb': 'model/gltf-binary', '.png': 'image/png',
  '.jpg': 'image/jpeg', '.webp': 'image/webp', '.ktx2': 'image/ktx2', '.css': 'text/css'};

export function serve(root, port = 0) {
  root = fs.realpathSync(root);
  const server = http.createServer((req, res) => {
    const url = new URL(req.url, 'http://127.0.0.1');
    if (url.pathname === '/favicon.ico') { res.writeHead(204).end(); return; }
    let file;
    try { file = fs.realpathSync(path.join(root, decodeURIComponent(url.pathname))); } catch { file = null; }
    if (file && url.pathname.endsWith('/') && fs.existsSync(path.join(file, 'index.html'))) file = path.join(file, 'index.html');
    if (!['GET', 'HEAD'].includes(req.method) || !file || !(file + path.sep).startsWith(root + path.sep) ||
        !fs.statSync(file).isFile()) {
      res.writeHead(404).end();
      return;
    }
    res.writeHead(200, {'Content-Type': types[path.extname(file)] || 'application/octet-stream',
      'Content-Length': fs.statSync(file).size, 'Cache-Control': 'no-store',
      'Cross-Origin-Opener-Policy': 'same-origin', 'Cross-Origin-Embedder-Policy': 'require-corp'});
    if (req.method === 'HEAD') res.end(); else fs.createReadStream(file).pipe(res);
  });
  return new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(port, '127.0.0.1', () => resolve({server, port: server.address().port}));
  });
}

if (import.meta.url === `file://${process.argv[1]}`) {
  const {port} = await serve(process.argv[2] || new URL('build/site', import.meta.url).pathname, Number(process.argv[3] || 37920));
  console.log(`http://127.0.0.1:${port}/`);
}
