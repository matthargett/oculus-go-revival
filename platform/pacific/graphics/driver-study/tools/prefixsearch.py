import sys,itertools
sys.path.insert(0,'work/tools')
from qglhash import qglhash
target=int(sys.argv[1],16)
words=['debug','vendor','persist','sys','ro','qgl','vk','vulkan','adreno','gfx','qcom','config','settings','setting','dev','driver','graphics','gpu','qti','hw','egl','gles','test','override','ext','extension','extensions','enable','feature','log','vkdev','qglinternal','msm','hwui','profiler','scope','lnx','a5x','a6x','kgsl','opt','cfg','app']
seps=['.','_','']
found=[]
for n in range(1,5):
    for combo in itertools.product(words,repeat=n):
        for sep in ('.','_'):
            for tail in ('.','_',''):
                s=sep.join(combo)+tail
                if qglhash(s)==target: found.append(s)
print(found)
