import sys,os,json,collections
idx=json.load(open(sys.argv[1])); known=set(idx)
man=set(l.split('\t')[0] for l in open(sys.argv[3])) if len(sys.argv)>3 and os.path.exists(sys.argv[3]) else set()
new=collections.OrderedDict()
for f in sorted(os.listdir(sys.argv[2])):
    if not f.endswith('.hist'): continue
    org,repo,br=f[:-5].split('--',2)
    for l in open(os.path.join(sys.argv[2],f)):
        sha,path,commit,dt=l.split()
        if sha.strip('0')=='' or sha in known or sha in man: continue
        new.setdefault(sha,[]).append((org,repo,br,path,commit,dt))
for sha,l in new.items():
    o,r,b,p,c,dt=l[0]; print(sha,o,r,b,p,c,dt,len(l))
