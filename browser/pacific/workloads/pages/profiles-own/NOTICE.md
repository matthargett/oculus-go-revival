# What is fetched from webxr-input-profiles, and its licences

No file of https://github.com/immersive-web/webxr-input-profiles is kept
in this repository. The tools of this directory and the workloads' tests
use fifteen of its files, unchanged. A sixteenth file is fetched with
them: the text of the licence that one of the fifteen names and does not
hold (below). `locks/input-profiles.json` of the workloads names each
one by repository, commit and path, or by published package, version and
path, with its size and its SHA-256. `stage.mjs` fetches them from the
jsDelivr CDN into `build/cache`, which git ignores, and refuses a file
whose hash is not the pinned one:

```sh
# in browser/pacific/workloads
node stage.mjs --fetch input-profiles   # only these: 16 files, 46,218 bytes
node stage.mjs                          # with every other download, and stages them
```

| Fetched | From | Licence | The licence file fetched with it |
|---|---|---|---|
| The registry package's four schemas and `src/validateRegistryProfile.js` | the repository at commit `f4992299601614adbfefd398dc8e281556bb7444` (2026-04-23), `packages/registry`. Its `package.json` there says `@webxr-input-profiles/registry` 1.0.4 | W3C Software and Document License | `packages/registry/LICENSE.md`, which names the licence by an address, and the text itself, `LICENSE.W3C-20150513.txt` (next section) |
| The asset package's four schemas, `src/buildAssetProfile.js` and `src/expandRegistryProfile.js` | the same commit, `packages/assets`: `@webxr-input-profiles/assets` 1.0.19 | MIT, Copyright (c) 2019 Amazon | `packages/assets/LICENSE.md` |
| The motion-controllers library, `dist/motion-controllers.module.js` | the published package `@webxr-input-profiles/motion-controllers` 1.0.0. The file is built, so it is not in the repository | MIT, Copyright (c) 2019 Amazon | the package's `LICENSE.md` |

## Where the files go, and the licence texts with them

- `build/cache` holds each download under the hash of its address.
  `tools/upstream.mjs` reads the files from there for the tools and the
  tests, and checks each against the lock again.
- `node stage.mjs` puts a copy of each into the staged site, as it does
  for every lock, under `build/site`:
  `vendor/webxr-input-profiles/f49922996016/packages/registry`,
  `vendor/webxr-input-profiles/f49922996016/packages/assets` and
  `vendor/webxr-input-profiles/motion-controllers@1.0.0`.
  The three licence files are among the fifteen, so each package's
  licence file is fetched with its files and lies beside them in any
  staged copy. No page loads a file from these three directories.
- The two MIT files hold the licence text. The registry's licence file
  does not: it is three lines that name the W3C Software and Document
  License and link to
  https://www.w3.org/Consortium/Legal/copyright-software (read: the
  fetched file; the `LICENSE.md` at the root of the repository names
  the same licence by the same link). That licence asks for its full
  text with every copy of the work, so the text is fetched as the
  sixteenth file and staged beside the registry's licence file, as
  `vendor/webxr-input-profiles/f49922996016/packages/registry/LICENSE.W3C-20150513.txt`.
  That name is this project's: webxr-input-profiles has no such file.

## The text of the W3C licence: which one, and from where

The W3C address above serves a page of the W3C site, not a file at a
fixed revision, so a hash pinned to it could stop matching at any change
of that site. The text is taken from the SPDX licence list instead:
`text/W3C-20150513.txt` of https://github.com/spdx/license-list-data at
commit `31ba1a50e5397e00a304dbadc76531740e89ee48`, 1,807 bytes. On 30
December 2026 that commit was the repository's tag `v3.29.0` (run here:
`git ls-remote`).

It is the 2015 version of the licence. Run here on 30 December 2026,
with the W3C's pages as they were served that day:

- The pinned text is word for word the licence on
  https://www.w3.org/copyright/software-license-2015/ (layout aside),
  with `(c)` where the page has the copyright sign. That page says the
  version was in effect from 13 May 2015 to 31 December 2022.
- The address in the registry's licence file has no version in it. It
  answered with the 2023 version,
  https://www.w3.org/copyright/software-license-2023/ . That page says
  the 2023 version "updates identification of the copyright holder".
  Its licence differs from the pinned text in two places, both in the
  three conditions: "W3C software and document short notice" is in small
  letters, and the example of a copyright statement ends
  `Copyright © [$year-of-document] World Wide Web Consortium.` with the
  page's own address, where the 2015 text has
  `Copyright (c) [YEAR] W3C® (MIT, ERCIM, Keio, Beihang).`
- The SPDX list has one entry for both: `W3C-20150513` at the pinned
  commit gives the 2015 and the 2023 address (read:
  `json/details/W3C-20150513.json` there).

The 2023 wording is not fetched or staged; no copy of it at a fixed
revision was found. Whoever wants it with a staged copy has to add it
from the W3C address.

## What is done with them

- The schemas, the three source files and the library are used as
  fetched. Nothing writes to them. The licence files and the licence
  text are only fetched and staged.
- `tools/draft.mjs` makes the draft gamepad schema in memory, for the
  tests: the registry's `gamepad.schema.json` as fetched, with the one
  JSON Patch operation of `draft/gamepad.schema.change.json` applied.
  The result is not written to a file, not committed and not staged.
  Written out and passed on, it would be a changed copy of a file under
  the W3C licence, which asks for a notice of the change.
- `tools/build.mjs` runs the three source files on the profiles of this
  directory. What it writes (`profilesList.json`, a `profile.json` for
  each profile) is built from this directory's own files.

The library copy a page loads with `?models=profiles` is not one of
these: it is the file three.js r188 ships as
`examples/jsm/libs/motion-controllers.module.js`, pinned in
`locks/three.json` with the rest of three.js. It differs from the
published 1.0.0 file in one word of a comment, on line 341 (run here:
`diff` of the two staged files). The published file is also the one the
workloads stage for the Immersive Web samples
(`browser/pacific/samples/sources.lock`, `deps/motion.js`, the same
SHA-256).
