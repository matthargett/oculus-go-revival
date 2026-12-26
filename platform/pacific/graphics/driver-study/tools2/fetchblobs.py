# download unique blobs listed in the ls index (by git blob sha) via raw.githubusercontent.com, pinned to commit; verify git blob sha1.
import sys,json,re,os,hashlib,urllib.request,time
idx=json.load(open(sys.argv[1])); outdir=sys.argv[2]; pat=sys.argv[3]
os.makedirs(outdir,exist_ok=True)
man=os.path.join(outdir,'MANIFEST.tsv'); done=set()
if os.path.exists(man):
    for l in open(man): done.add(l.split('\t')[0])
mf=open(man,'a')
for sha,l in sorted(idx.items()):
    if sha in done or not re.search(pat,l[0][3]): continue
    org,repo,br,path,commit=l[-1]   # newest branch listing
    url='https://raw.githubusercontent.com/%s/%s/%s/%s'%(org,repo,commit,path)
    try:
        d=urllib.request.urlopen(urllib.request.Request(url,headers={'User-Agent':'curl/8'}),timeout=180).read()
    except Exception as e:
        print('FAIL',sha[:12],url,e); continue
    g=hashlib.sha1(b'blob %d\0'%len(d)+d).hexdigest()
    fn='%s__%s'%(sha[:12],os.path.basename(path))
    open(os.path.join(outdir,fn),'wb').write(d)
    mf.write('\t'.join([sha,fn,str(len(d)),hashlib.sha256(d).hexdigest(),'ok' if g==sha else 'GITSHA-MISMATCH(lfs?)',url])+'\n'); mf.flush()
    print('ok' if g==sha else 'MISMATCH',sha[:12],len(d),repo,br,path)
    time.sleep(0.2)
