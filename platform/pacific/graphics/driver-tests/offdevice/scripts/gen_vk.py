# SPDX-License-Identifier: Apache-2.0
# Generate arm64 trampolines for every Vulkan command prototype in vulkan_core.h.
# usage: gen_vk.py <vulkan_core.h> <out.S> <out_names.inc>
import re,sys
src=open(sys.argv[1]).read()
names=[]
for m in re.finditer(r'VKAPI_ATTR\s+[\w\s\*]+?VKAPI_CALL\s+(vk\w+)\s*\(',src):
    if m.group(1) not in names: names.append(m.group(1))
own={'vkCreateInstance','vkEnumerateInstanceExtensionProperties','vkEnumerateInstanceLayerProperties','vkEnumerateInstanceVersion',
     'vkGetInstanceProcAddr','vkGetDeviceProcAddr','vkCreateDevice'}
names=[n for n in names if n not in own]
with open(sys.argv[2],'w') as f:
    f.write('\t.text\n')
    for i,n in enumerate(names):
        f.write(f'\t.globl {n}\n\t.type {n},%function\n\t.balign 16\n{n}:\n\tadrp x16, vkshim_slots+{i*8}\n\tldr x16,[x16,#:lo12:vkshim_slots+{i*8}]\n\tmov w17,#{i}\n\tbr x16\n\t.size {n},.-{n}\n')
with open(sys.argv[3],'w') as f:
    for n in names: f.write(f'"{n}",\n')
print(len(names),'trampolines')
