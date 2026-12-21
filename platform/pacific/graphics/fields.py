# SPDX-License-Identifier: Apache-2.0
"""Enumerate scalar and fixed-array fields from the Android NDK Vulkan headers."""
from pathlib import Path
import re
import sys

header = Path(sys.argv[1]).read_text()
for kind in ('Features', 'Limits', 'SparseProperties', '16BitStorageFeatures',
             'MultiviewFeatures', 'MultiviewProperties', 'VariablePointersFeatures',
             'ProtectedMemoryFeatures', 'SamplerYcbcrConversionFeatures',
             'ShaderDrawParametersFeatures', 'PointClippingProperties',
             'Maintenance3Properties', 'SubgroupProperties', 'ProtectedMemoryProperties'):
    name = 'VkPhysicalDevice' + kind
    block = header.split('typedef struct ' + name + ' {', 1)[1].split('}', 1)[0]
    print('static void dump(Json &j, const ' + name + '& p) {')
    for ln in block.strip().splitlines():
        key = ln.split()[-1].split('[')[0].strip('*;')
        if key in ('pNext', 'sType'):
            continue
        if not re.fullmatch(r'\w+', key):
            raise ValueError(ln)
        if 'VkBool32' in ln:
            print(f'    j.flag("{key}", p.{key});')
        elif '[' in ln:
            print(f'    j.array("{key}"); for (auto x : p.{key}) j.number(x); j.end();')
        else:
            print(f'    j.number("{key}", p.{key});')
    print('}')

print('static const struct { VkFormat value; const char *name; } formats[] = {')
for name, value in re.findall(r'\b(VK_FORMAT_[\w]+) = (\d+),', header):
    if 1 <= int(value) <= 184 or 1000156000 <= int(value) <= 1000156033:
        print(f'    {{{name}, "{name}"}},')
print('};')
