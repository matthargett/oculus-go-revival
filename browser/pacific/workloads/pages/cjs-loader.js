// SPDX-License-Identifier: BSD-3-Clause
// Minimal CommonJS loader for the offline workload pages (classic script).
// Browsers have no CommonJS, so the sources are fetched up front and each one
// is then evaluated once, synchronously, inside the
// `function (module, exports, require) {...}` wrapper that bundlers emit.
//
//   await pacificRequire.preload(['../vendor/x/index.cjs'], {'x': '../vendor/x/index.cjs'});
//   const x = pacificRequire('x');          // or a URL, or './relative' inside a module
(() => {
  'use strict';
  const sources = new Map(), modules = new Map(), names = new Map();
  const absolute = (url, base = document.baseURI) => new URL(url, base).href;

  function resolve(id, parent) {
    if (names.has(id)) return names.get(id);
    if (!/^(\.{0,2}\/|https?:)/.test(id)) throw Error(`pacificRequire: no URL is mapped to "${id}"`);
    const url = absolute(id, parent);
    return [url, `${url}.js`, `${url}.cjs`, `${url}/index.js`].find(u => sources.has(u)) ?? url;
  }

  function load(url) {
    const cached = modules.get(url);
    if (cached) return cached.exports;      // also what a cyclic require sees
    if (!sources.has(url)) throw Error(`pacificRequire: ${url} was not preloaded`);
    const module = {id: url, exports: {}, loaded: false};
    modules.set(url, module);
    const body = new Function('module', 'exports', 'require', `${sources.get(url)}\n//# sourceURL=${url}`);
    body.call(module.exports, module, module.exports, id => load(resolve(id, url)));
    module.loaded = true;
    return module.exports;
  }

  const pacificRequire = id => load(resolve(id, document.baseURI));
  // Fetches same-origin CommonJS files; `map` gives bare names their URL.
  pacificRequire.preload = async (urls, map = {}) => {
    for (const [name, url] of Object.entries(map)) names.set(name, absolute(url));
    await Promise.all(urls.map(async u => {
      const url = absolute(u);
      if (new URL(url).origin !== location.origin) throw Error(`pacificRequire: ${url} is not same-origin`);
      if (sources.has(url)) return;
      const response = await fetch(url);
      if (!response.ok) throw Error(`pacificRequire: ${url}: HTTP ${response.status}`);
      sources.set(url, await response.text());
    }));
  };
  pacificRequire.loaded = () => [...modules.values()].filter(m => m.loaded).map(m => m.id);
  globalThis.pacificRequire = pacificRequire;
})();
