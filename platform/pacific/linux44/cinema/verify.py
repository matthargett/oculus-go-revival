# SPDX-License-Identifier: GPL-2.0-only
import os, array, math, subprocess
ff=os.environ.get("FFMPEG","ffmpeg")
def data(args):
 return subprocess.check_output([ff,'-hide_banner','-loglevel','error','-i','assets/cinema.mp4']+args+['-'])
b=data(['-an','-vf','scale=128:36','-pix_fmt','gray','-f','rawvideo'])
assert len(b)==128*36*180, len(b)
def eye(i,k):
 start=i*128*36+k*64
 return b''.join(b[start+r*128:start+r*128+64] for r in range(36))
def diff(x,y):
 return sum(abs(a-b) for a,b in zip(x,y))/len(x)
stereo=[diff(eye(i,0),eye(i,1)) for i in range(180)]
motion=[diff(eye(i,0),eye(i-1,0)) for i in range(1,180)]
pcm=array.array('h',data(['-vn','-f','s16le']))
rms=[math.sqrt(sum(x*x for x in pcm[i::2])/(len(pcm)//2)) for i in range(2)]
print('180 frames, eye delta',sum(stereo)/180,'motion',sum(motion)/179,'stereo frames',len(pcm)//2,'rms L/R',rms)
assert min(rms)>50 and 286000<=len(pcm)//2<=291000 and pcm[::2]!=pcm[1::2]
assert sum(stereo)>90 and sum(motion)>50
