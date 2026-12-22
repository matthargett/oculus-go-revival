#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Make a private Sponza-only bundle after running stage.py and build.sh."""
from pathlib import Path
import hashlib
import json
import posixpath
import re
import shutil
import subprocess
import tempfile
import zipfile

src=Path(__file__).resolve().parent
output=src/'build/sponza'
output.mkdir(exist_ok=False)
target=output/'samples.zip'
tmp=tempfile.TemporaryDirectory(dir=src/'build')
dest=Path(tmp.name)/'samples'
(dest/'build').mkdir(parents=True)
for name in ('AndroidManifest.xml','Main.java','stage.py','build.sh'):
    shutil.copyfile(src/name,dest/name)
shutil.copyfile(src.parent/'index.html',dest.parent/'index.html')
shutil.copy(src/'build/debug.keystore',dest/'build/debug.keystore')

def digest(file):
    h=hashlib.sha256()
    with file.open('rb') as f:
        for chunk in iter(lambda:f.read(1024*1024),b''):h.update(chunk)
    return h.hexdigest()
pins=(src/'sources.lock').read_text().splitlines()
expected={line.split()[1]:line.split()[0] for line in pins}
if digest(src/'build/samples.zip')!=expected['samples.zip']:
    raise ValueError('Unverified upstream ZIP')
if 'DIGEST = "'+expected['samples.zip']+'"' not in (src/'SampleServer.java').read_text():
    raise ValueError('Server and pinned archive disagree')
prefix='webxr-samples-6d548461574f733e2d0578deb32b6f0387735dab/'
found=set()
with zipfile.ZipFile(src/'build/samples.zip') as z:
    entries={n[len(prefix):] for n in z.namelist() if n.startswith(prefix)}
    def take(path):
        if path in found:return
        if path not in entries:raise ValueError(path)
        found.add(path)
        if not path.endswith(('.html','.js','.css','.gltf')):return
        text=z.read(prefix+path).decode('utf-8')
        if path.endswith('.gltf'):
            gltf=json.loads(text)
            links=[a['uri'] for a in gltf['images']+gltf['buffers']]
        else:
            links=re.findall(r"""['"](\.{1,2}/[A-Za-z0-9_/\.\-]+\.(?:js|html|gltf|bin|png|svg|jpg|css|json|glb))['"]""",text)
        for link in links:
            take(posixpath.normpath(posixpath.join(posixpath.dirname(path),link)))
    take('tests/sponza.html')
    take('LICENSE.md' if 'LICENSE.md' in entries else 'LICENSE')
    for name in entries:
        if name.startswith('media/gltf/sponza/') and name.endswith('.md'):take(name)
    assert len([f for f in found if f.endswith(('.jpg','.png')) and '/sponza/' in f])==69
    assert 'media/gltf/sponza/Sponza.bin' in found
    assert 'js/render/nodes/input-renderer.js' in found
    with zipfile.ZipFile(target,'w') as out:
        for name in sorted(found):
            out.writestr(zipfile.ZipInfo(prefix+name),z.read(prefix+name),compress_type=zipfile.ZIP_DEFLATED,compresslevel=6)
    with zipfile.ZipFile(target) as reduced:
        assert len(reduced.infolist())==len(found)
        for name in reduced.namelist():
            assert z.read(name)==reduced.read(name)
    print('Sponza unmodified entries',len(found))
target_hash=digest(target)
print(target_hash,target.stat().st_size)
(output/'files.txt').write_text('\n'.join(sorted(found))+'\n')
(dest/'SampleServer.java').write_text((src/'SampleServer.java').read_text().replace(expected['samples.zip'],target_hash))
dependencies=[]
for line in pins:
    sha,path,url=line.split()
    if path.startswith('deps/profiles/') or path=='deps/motion.js':
        file=src/'build'/path
        assert digest(file)==sha
        staged=dest/'build'/path
        staged.parent.mkdir(exist_ok=True,parents=True)
        shutil.copyfile(file,staged)
        dependencies.append(line)
(dest/'sources.lock').write_text('\n'.join(dependencies)+'\n')

subprocess.run(['bash',str(dest/'build.sh')],check=True)
apk=output/'WebSamples.apk'
shutil.copyfile(dest/'build/WebSamples.apk',apk)
(output/'SHA256SUMS').write_text(f'{target_hash}  samples.zip\n{digest(apk)}  WebSamples.apk\n')
tmp.cleanup()
