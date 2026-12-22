#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Generate the private Dawn descriptors and run a host mock of the Vulkan transfer."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent

def section(text, start, end):
    pos = text.index(start)
    return text[pos:text.index(end, pos)]


def run(c, d, vk, base):
    lock = json.loads((HERE / 'lock.json').read_text())
    for name, digest in lock['inputs'].items():
        path = (c if name.startswith('c/') else d) / name[2:]
        data = path.read_bytes()
        if hashlib.sha256(data).hexdigest() != digest:
            raise ValueError(f'Wrong source revision: {path}')
        (base / name).parent.mkdir(parents=True, exist_ok=True)
        (base / name).write_bytes(data)

    for key, patch in [('d','dawn'), ('c','chromium'), ('c','blink')]:
        subprocess.run(['patch','-p1','-f','-i', HERE / (patch+'.patch')],
                       cwd=base / key, check=True)
    generator = d / 'generator'
    inc = base / 'out'
    version = base / 'VERSION'
    version.write_text(lock['d'])
    for tool, args in [
        ('dawn_version_generator.py', ['gen', '--dawn-dir', d, '--version-file', version,
                                       '--version-json', d / 'src/dawn/dawn_version.json']),
        ('dawn_json_generator.py', ['--dawn-json', base / 'd/src/dawn/dawn.json',
                                    '--targets', 'headers,cpp_headers'])]:
        subprocess.run([sys.executable, '-B', generator / tool, *args,
                        '--template-dir', generator / 'templates', '--output-dir', inc], check=True)
    common = Path('gpu/command_buffer/common')
    include = base/'include'
    (include/common).mkdir(parents=True)
    (include/common/'gpu_command_buffer_common_export.h').write_text(
        '#define GPU_COMMAND_BUFFER_COMMON_EXPORT\n')
    (include/common/'shared_image_usage.h').write_bytes((c/common/'shared_image_usage.h').read_bytes())
    (include/'vulkan').symlink_to(vk.resolve(),target_is_directory=True)
    if (vk.parent/'vk_video').is_dir():
        (include/'vk_video').symlink_to((vk.parent/'vk_video').resolve(),target_is_directory=True)
    a = (base/'c/gpu/command_buffer/service/shared_image/dawn_ahardwarebuffer_image_representation.cc').read_text()
    b = (base/'c/third_party/blink/renderer/modules/xr/xr_gpu_swap_chain.cc').read_text()
    src = base/'d/src/dawn/native/vulkan'
    sm = (src/'SharedTextureMemoryVk.cpp').read_text()
    tex = (src/'TextureVk.cpp').read_text()
    pieces = {
        'LABEL': section(a,'bool IsMonadoAtlas(', '}  // namespace'),
        'GATE': section(a,'  const bool atlas =', '  wgpu::TextureDescriptor texture_descriptor;'),
        'LAYOUT': section(a,'  // TODO(crbug.com/327111284)', '  wgpu::SharedFence shared_fence;'),
        'TRANSPORT': section(b,'  wgpu::TextureDescriptor transport =', '  scoped_refptr<WebGPUMailboxTexture>'),
        'DECL': section((src/'TextureVk.h').read_text(),'    void SetPendingAcquire(', '  private:'),
        'VALIDATE': section(sm,'    DAWN_INVALID_IF(vkLayoutBeginState->useForeignGeneralLayout', '    for (auto [i, fence]'),
        'PENDING': section(sm,'    static_cast<SharedTexture*>(texture)->SetPendingAcquire(', '    // TODO'),
        'SET': section(tex,'void SharedTexture::SetPendingAcquire(', 'MaybeError SharedTexture::AddWaitRequirements('),
        'RELEASE': section(tex,'void ImportedTextureBase::TransitionEagerlyForExport(', 'bool ImportedTextureBase::CanReuseWithoutBarrier('),
        'ACQUIRE': section(tex,'void ImportedTextureBase::TweakTransition(', 'MaybeError ImportedTextureBase::EndAccess('),
        'END': section(tex,'MaybeError ImportedTextureBase::EndAccess(', 'MaybeError ImportedTextureBase::OnBeforeSubmit(')
    }
    text = (HERE/'check.cc').read_text()
    for key, fragment in pieces.items():
        text = text.replace('/*'+key+'*/', fragment)
    (base/'main.cc').write_text(text)
    exe=base/'check'
    subprocess.run([os.environ.get('CXX','c++'),'-std=c++20','-Wall','-Werror',
                    '-I',inc/'include','-I',d/'include','-I',include,base/'main.cc','-o',exe],check=True)
    subprocess.run([exe],check=True)
    print('Passed generated Dawn and Chromium types, admission, packing and mocked Vulkan transfers')


if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('chromium',type=Path)
    ap.add_argument('dawn',type=Path)
    ap.add_argument('vulkan',type=Path,help='Directory containing vulkan_core.h')
    args=ap.parse_args()
    with tempfile.TemporaryDirectory() as out:
        run(args.chromium.resolve(),args.dawn.resolve(),args.vulkan.resolve(),Path(out))
