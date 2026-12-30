# download the lib64 Adreno driver set for one repo/branch listing into its own directory (pinned to commit); verify git blob sha.
import sys,os,hashlib,urllib.request,re
lst,outdir=sys.argv[1],sys.argv[2]; sub=sys.argv[3] if len(sys.argv)>3 else ''
org,repo,br=os.path.basename(lst)[:-4].split('--',2)
os.makedirs(outdir,exist_ok=True); mf=open(os.path.join(outdir,'SOURCE.tsv'),'a')
for line in open(lst):
    sha,path,commit=line.split()
    if 'lib64/' not in path or (sub and sub not in path) or path.endswith('.fw'): continue
    if not re.search(r'(vulkan\.[A-Za-z0-9_]+|libGLESv2_adreno|libgsl|libllvm-glnext|libadreno_utils|libEGL_adreno|libq3dtools_adreno|libllvm-qgl)\.so$',path): continue
    fn=os.path.basename(path)
    if os.path.exists(os.path.join(outdir,fn)): continue
    url='https://raw.githubusercontent.com/%s/%s/%s/%s'%(org,repo,commit,path)
    d=urllib.request.urlopen(urllib.request.Request(url,headers={'User-Agent':'curl/8'}),timeout=300).read()
    ok=hashlib.sha1(b'blob %d\0'%len(d)+d).hexdigest()==sha
    open(os.path.join(outdir,fn),'wb').write(d)
    mf.write('\t'.join([fn,str(len(d)),hashlib.sha256(d).hexdigest(),sha,'ok' if ok else 'MISMATCH',url,br])+'\n'); print(fn,len(d),'ok' if ok else 'MISMATCH')
