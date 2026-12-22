#!/bin/bash
# Host-only audit of the diagnostic builds. No device or network access.
set -euo pipefail
cd "$(dirname "$0")"
umask 077
source ./common.sh
"${CXX:-c++}" -std=c++17 -O2 -Wall -Wextra -Werror test.cpp -o build/audit-test
build/audit-test
"$SHADER_TOOLS/spirv-val" --target-env vulkan1.0 build/present.vert.spv
"$SHADER_TOOLS/spirv-val" --target-env vulkan1.0 build/present.frag.spv
export RUNTIME_APK=pacificxr14-check.apk
if [[ ${USE_IMU:-0} = 1 ]]; then
    export RUNTIME_APK=pacificxr14-imu.apk
    ./motion.sh --test
fi
for apk in broker.apk "$RUNTIME_APK" prism14-full-{vulkan,gles,dawn}.apk; do
    "$BUILD_TOOLS/apksigner" verify "$apk"
done
python3 -B - <<'PY'
import hashlib,os,pathlib,re,subprocess,tempfile,zipfile
Path=pathlib.Path
scene=Path(os.environ['REPO'])/'openxr/scene'
base=Path('clients')
for file in ['quality.h','prism.h','vulkan.cpp','gles.cpp','shaders.py','bounce.glsl','scene.glsl','resolve.glsl',
             'dawn/start.h','dawn/stereo.h','dawn/renderer.cpp','dawn/prism.wgsl']:
    expected_input=(scene/file).read_bytes()
    if os.getenv('XR_SHADOW_CULL')=='1' and file.endswith(('.glsl','.wgsl')):
        from scaling.shadow import specialize
        expected_input=specialize(Path(file).name,expected_input.decode()).encode()
    if os.getenv('XR_DETAIL')=='1':
        from scaling.detail import apply, gl_tile
        tile=gl_tile((scene/'scene.glsl').read_text())
        expected_input=apply(Path(file).name,expected_input.decode(),tile).encode()
    if os.getenv('XR_BEAM_LOD')=='1' and file.endswith(('.glsl','.wgsl')):
        from scaling.lighting import specialize
        expected_input=specialize(Path(file).name,expected_input.decode()).encode()
    assert expected_input==(base/Path(file).name).read_bytes(), file
from scaling.client import configure
option=os.getenv('XR_RENDER_WIDTH')
interleave=os.getenv('PACIFIC_VK_INTERLEAVE','0')
assert interleave in ('0','control','yield','profile','profile-base','profile-control')
dawn_vk=os.getenv('PACIFIC_DAWN_VULKAN','0')
assert dawn_vk in ('0','1','verify')
client=configure((scene/'prism.cpp').read_text(),option,os.getenv('XR_EYE_WIDTH'))
if dawn_vk!='0':
    from runpy import run_path
    encode=os.getenv('PACIFIC_DAWN_ENCODE','0')
    client=run_path('dawn-vk/prepare.py')['prepare'](client,dawn_vk,encode)
    assert (base/'dawn-encode-mode.h').read_text()==f'#define PRISM_DAWN_ENCODE {encode}\n'
assert client==(base/'prism.cpp').read_text()
imu=os.environ.get('USE_IMU')=='1'
runtime=Path('build/runtime_go.cpp').read_text()
if imu:
    assert 'trackingProperties.orientationTracking = pacificMotionSupported()' in runtime
    assert 'pacificMotionTracked()) state->viewStateFlags |= XR_VIEW_STATE_ORIENTATION_TRACKED_BIT' in runtime
    assert 'pacificMotionTracked()) loc->locationFlags |= XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT' in runtime
else:
    assert 'trackingProperties.orientationTracking = XR_FALSE;' in runtime
    assert 'XR_VIEW_STATE_ORIENTATION_TRACKED_BIT' not in runtime
assert 'trackingProperties.positionTracking = XR_FALSE;' in runtime
readelf=Path(os.environ['TOOL'])/'llvm-readelf'
loader=Path(os.environ['KHR_LOADER']).read_bytes()
assert hashlib.sha256(loader).hexdigest()=='49a3cb45735a23e596711ba3127e407cd34a0ce2ed09dbd4f1d1839006b96d0f'
for target in ['runtime','gles','vulkan','dawn']:
    path=os.environ['RUNTIME_APK'] if target=='runtime' else 'prism14-full-'+target+'.apk'
    name='libpacificxr.so' if target=='runtime' else 'libprism.so'
    expected=['libvulkan.so'] if target=='vulkan' or (target=='dawn' and dawn_vk!='0') else ['libEGL.so','libGLESv3.so']
    if target=='runtime': expected.append('libvulkan.so')
    else: expected.append('libopenxr_loader.so')
    if target=='dawn': expected.append('libz.so')
    if target!='runtime':
        xml=subprocess.check_output([str(Path(os.environ['BUILD_TOOLS'])/'aapt'),
                                     'dump','xmltree',path,'AndroidManifest.xml'],text=True)
        lines=[line for line in xml.splitlines() if 'android:noHistory(' in line]
        assert len(lines)==1 and lines[0].strip().endswith('0xffffffff'), (path,lines)
    prefix='lib/arm64-v8a/'
    with zipfile.ZipFile(path) as apk, tempfile.TemporaryDirectory(dir='build') as td:
        libs=[p for p in apk.namelist() if p.endswith('.so')]
        expect={prefix+name}
        if target!='runtime':
            expect.add(prefix+'libopenxr_loader.so')
            assert apk.read(prefix+'libopenxr_loader.so')==loader
        assert set(libs)==expect and len(libs)==len(expect)
        so=Path(apk.extract(prefix+name,td))
        if target in ('vulkan','runtime'):
            assert (b'XR_FAULT api=' in so.read_bytes())==(os.getenv('PACIFIC_VK_FAULTS')=='1')
        if target=='runtime':
            assert (b'XR_MOTION' in so.read_bytes())==imu
            assert (b'XR_PERF n=' in so.read_bytes())==(os.getenv('XR_PERF')=='1')
        else:
            assert (b'shadow_cull=1' in so.read_bytes())==(os.getenv('XR_SHADOW_CULL')=='1')
            assert (b'floor_detail=1' in so.read_bytes())==(os.getenv('XR_DETAIL')=='1')
            assert (b'beam_lod=1' in so.read_bytes())==(os.getenv('XR_BEAM_LOD')=='1')
            assert (b'XR_CLIENT n=' in so.read_bytes())==bool(option)
            timed=os.getenv('XR_GPU')=='1' or (target=='vulkan' and interleave.startswith('profile'))
            for marker in (b'XR_TIMER ', b'XR_DRAW n='):
                assert (marker in so.read_bytes())==timed
        if target=='dawn':
            assert (b'Dawn Vulkan ready' in so.read_bytes())==(dawn_vk!='0')
            assert (b'DVK acquired XR eyes' in so.read_bytes())==(dawn_vk=='verify')
            assert (b'DVK pre-encode enabled' in so.read_bytes())==(os.getenv('PACIFIC_DAWN_ENCODE')=='1')
            assert (b'DVK extrema bytes=' in so.read_bytes())==(os.getenv('PACIFIC_DAWN_EXTREMA')=='1')
            assert (b'DVK eye uniform' in so.read_bytes())==(os.getenv('PACIFIC_DAWN_EYE_UNIFORM')=='1')
        info=subprocess.check_output([readelf,'-h','-d','--dyn-syms',so],text=True)
        assert 'AArch64' in info and ('xrNegotiateLoaderRuntimeInterface' if target=='runtime' else 'ANativeActivity_onCreate') in info
        deps=set(re.findall(r'Shared library: \[(.*)\]',info))
        assert set(expected)<=deps and deps<=set(expected+['liblog.so','libandroid.so','libdl.so','libm.so','libc.so']),deps
        if target=='runtime':
            assert (b'XR_REPLAY api=warp' in so.read_bytes())==(os.getenv('PACIFIC_VK_REPLAY')=='1')
        if target=='vulkan':
            samples=os.getenv('PACIFIC_VK_SAMPLES','')
            rate=os.getenv('PACIFIC_VK_SAMPLE_RATE','0')
            assert (samples,rate) in [('','0'),('1','0'),('2','0'),('4','0'),('2','1'),('4','1')]
            assert (b'XR_MSAA requested=' in so.read_bytes())==bool(samples)
            assert (b'XR_MSAA samples=' in so.read_bytes())==(samples in ('2','4'))
            resolve=os.getenv('PACIFIC_VK_RESOLVE','')
            assert resolve in ('','ray','pixel','both')
            assert (b'XR_EYEEFF mode=' in so.read_bytes())==bool(resolve)
            if resolve:
                assert not samples and os.getenv('PACIFIC_VK_STEREO_TEST')!='negative'
                assert ('XR_EYEEFF mode='+resolve).encode() in so.read_bytes()
            split=os.getenv('PACIFIC_VK_SPLIT_REPLAY')=='1'
            subpasses=os.getenv('PACIFIC_VK_SUBPASS_REPLAY')=='1'
            spare=os.getenv('PACIFIC_VK_SPARE_REPLAY')=='1'
            probe=os.getenv('PACIFIC_VK_MRT_PROBE','')
            check=os.getenv('PACIFIC_VK_STEREO_TEST','0')
            comparison=os.getenv('PACIFIC_VK_RESOLVE_COMPARE','0')
            split_submit=interleave not in ('0','profile-base')
            assert interleave=='0' or (spare and check=='1' and comparison=='0' and os.getenv('XR_GPU')!='1')
            assert (b'XR_SPLIT mode=' in so.read_bytes())==split_submit
            assert (b'xrYieldWarpPACIFIC' in so.read_bytes())==(interleave in ('yield','profile'))
            if split_submit:
                assert ('XR_SPLIT mode='+interleave+' ').encode() in so.read_bytes()
            assert comparison in ('0','1')
            assert (b'XR_RESOLVE_DIFF done' in so.read_bytes())==(comparison=='1')
            assert comparison=='0' or (check=='1' and resolve=='both')
            assert not resolve or ((subpasses or spare) and not probe)
            assert not samples or (subpasses and check=='0' and not probe)
            assert check in ('0','1','negative')
            negative=check=='negative'
            assert check=='0' or ((subpasses or spare) and not probe)
            assert not negative or subpasses
            assert (b'XR_STEREO_TEST mode=' in so.read_bytes())==(check!='0')
            assert probe in ('','single','paired') and (not probe or subpasses)
            assert (b'XR_MRT submit=' in so.read_bytes())==bool(probe)
            assert (b'Vulkan 1.1 diagnostic replay mask=3' in so.read_bytes())==(probe=='single')
            assert sum((split,subpasses,spare))<=1
            assert (b'Vulkan 1.1 multiview replay mask=7 eyes=1,2' in so.read_bytes())==spare
            assert (b'XR_REPLAY api=scene' in so.read_bytes())==(split or subpasses or spare)
            assert (b'Vulkan 1.1 multiview replay masks=1,2' in so.read_bytes())==(subpasses and probe!='single' and not negative)
            assert (b'Vulkan 1.1 two-pass stereo replay' in so.read_bytes())==split
            assert (b'Vulkan 1.1 native multiview enabled' in so.read_bytes())==(negative or not (split or subpasses or spare))
        print(target,hashlib.sha256(so.read_bytes()).hexdigest(),' '.join(sorted(deps)))
PY
