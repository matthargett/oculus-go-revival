import json,re,os,collections,sys
R='work/'
idx=json.load(open(R+'trawl/_ls_index.json'))
ident={x['file']:x for x in json.load(open(R+'trawl/themuppets_ident.json'))}
ident.update({x['file']:x for x in json.load(open(R+'trawl/themuppets_hist_ident.json'))})
man={}
for l in open(R+'trawl/themuppets/MANIFEST.tsv'):
    p=l.rstrip('\n').split('\t'); man[p[1]]=p
cls={}
for l in open(R+'trawl/themuppets_chipclass.txt'):
    if l.startswith('ERR'): continue
    f=l.split()[0]; a5=l.split('A5x:')[1].split('|')[0].strip()
    ids=sorted(set(int(x) for x in re.findall(r'(\d{3})\[',a5)))
    cls[f]=(ids, re.findall(r'540\[([0-9a-f]+)',a5), re.findall(r'530\[([0-9a-f,]+)',a5))
rows=[]
for fn,x in ident.items():
    sha=fn.split('__')[0]
    full=[k for k in idx if k.startswith(sha)]
    srcs=collections.OrderedDict()
    for k in full:
        for o,r,b,p,c in idx[k]:
            srcs.setdefault(('gitlab:the-muppets/' if o.startswith('gl-') else 'TheMuppets/')+r.replace('proprietary_vendor_','pv_')+(':'+p.split('/proprietary')[0] if not p.startswith('proprietary') else ''),[]).append(b.replace('lineage-',''))
    v=(x.get('verlit') or ['?'])[0] if x.get('verlit') else '?'
    ids,g540,g530=cls.get(fn[:46] if fn[:46] in cls else fn,([],[],[]))
    for k in cls:
        if k.startswith(sha): ids,g540,g530=cls[k]
    rows.append(dict(fn=fn,ver=v,build=x.get('build') or '',date=x.get('date') or '',cc=x.get('compiler') or '',size=x['size'],sha256=x['sha256'],bid=x.get('buildid') or '',soname=x.get('soname'),bits=x.get('bits'),ids=ids,g540=g540,g530=g530,srcs=srcs,url=(man.get(fn) or ['']*6)[5]))
def vkey(r):
    try: return float(r['ver'])
    except: return 0
rows.sort(key=lambda r:(vkey(r),r['date'][6:]+r['date'][:5],r['build']))
out=[]
out.append('| ver | git build (Driver Build) | date | compiler | size | sha256 (first 16) | GNU build-id (first 16) | SONAME | A5x code ids found (movk/switch) | A530 | A540 | sources (repo [branches]) |')
out.append('|---|---|---|---|---|---|---|---|---|---|---|---|')
for r in rows:
    if vkey(r)<384: continue
    a530='YES @'+r['g530'][0] if 530 in r['ids'] else 'no'
    a540='YES gate@'+r['g540'][0] if 540 in r['ids'] else 'no'
    s='; '.join('%s [%s]'%(k,','.join(v)) for k,v in list(r['srcs'].items())[:5])+(' …' if len(r['srcs'])>5 else '')
    out.append('| %s | %s | %s | %s | %d | %s | %s | %s | %s | %s | %s | %s |'%(r['ver'],r['build'].split(',')[0],r['date'],r['cc'],r['size'],r['sha256'][:16],r['bid'][:16],r['soname'],','.join(map(str,r['ids'])) or 'none',a530,a540,s))
open(R+'out2/inv_table.md','w').write('\n'.join(out)+'\n')
json.dump(rows,open(R+'out2/inv_rows.json','w'),indent=0)
print(len(rows),'rows;',sum(1 for r in rows if vkey(r)>=384),'>=384;',sum(1 for r in rows if vkey(r)>415 and 540 in r['ids']),'A5x newer than 415')
old=[r for r in rows if vkey(r)<384]
print('older/unknown versions:',collections.Counter(r['ver'] for r in old))
