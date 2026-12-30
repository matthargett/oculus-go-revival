# SPDX-License-Identifier: Apache-2.0
# Apply the 24-byte LB-1 patch from reports/latent_bugs.md to a COPY of vulkan.msm8996.so (build 512.384).
# usage: apply_lb1_patch.py <original.so> <patched-copy.so>
import sys
OFF=0xf0fb8
OLD=bytes.fromhex('296a6ef8260c40b9297976b8c700050bbf00076b62030054')
NEW=bytes.fromhex('246a6ef8260c40b9640400b4897876b8c700050b66030034')
d=bytearray(open(sys.argv[1],'rb').read())
if d[OFF:OFF+len(OLD)]!=OLD: sys.exit('bytes at 0x%x do not match the expected original'%OFF)
d[OFF:OFF+len(NEW)]=NEW
open(sys.argv[2],'wb').write(d)
print('patched',sys.argv[2])
