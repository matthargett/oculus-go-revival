# index the ls-tree listings: unique blobs by git blob sha
import sys,os,collections,json,re
d=sys.argv[1]; idx=collections.defaultdict(list)
for f in sorted(os.listdir(d)):
    if not f.endswith('.txt'): continue
    org,repo,br=f[:-4].split('--',2)
    for line in open(os.path.join(d,f)):
        p=line.split()
        if len(p)<3: continue
        idx[p[0]].append((org,repo,br,p[1],p[2]))
json.dump(idx,open(sys.argv[2],'w'))
pat=sys.argv[3] if len(sys.argv)>3 else r'lib64/.*vulkan'
n=0
for sha,l in sorted(idx.items(),key=lambda kv:kv[1][0]):
    if not re.search(pat,l[0][3]): continue
    n+=1
    repos=collections.OrderedDict()
    for o,r,b,p,c in l: repos.setdefault(r.replace('proprietary_vendor_','')+':'+p,[]).append(b.replace('lineage-',''))
    print(sha[:12],' | '.join('%s [%s]'%(k,','.join(v)) for k,v in list(repos.items())[:4]), '...' if len(repos)>4 else '')
print(n,'unique',file=sys.stderr)
