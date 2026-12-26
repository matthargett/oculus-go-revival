# Query vulkan.gpuinfo.org report listing (DataTables server-side API). Generic client; no identifying info.
import sys, json, urllib.request, urllib.parse, time, re
def q(colsearch, filt=None, length=100, start=0):
    cols=['id','device','driver','api','vendor','devicetype','osname','osversion','osarchitecture','compare']
    p=[('draw','1'),('start',str(start)),('length',str(length)),('order[0][column]','id'),('order[0][dir]','desc'),('search[value]',''),('search[regex]','false')]
    for i,c in enumerate(cols):
        p+= [('columns[%d][data]'%i,c),('columns[%d][name]'%i,''),('columns[%d][searchable]'%i,'true'),('columns[%d][orderable]'%i,'true'),
             ('columns[%d][search][value]'%i,colsearch.get(c,'')),('columns[%d][search][regex]'%i,'false')]
    keys=['submitter','devicelimit','devicelimitvalue','devicename','displayname','extension','extensionname','extensionfeature','extensionproperty','extensionpropertyvalue','instanceextension','instancelayer','platform','corefeature','coreproperty','corepropertyvalue','core','profile','lineartilingformat','optimaltilingformat','bufferformat','featureflagbit','option','apiversion','age']
    for k in keys: p.append(('filter[%s]'%k,(filt or {}).get(k,'')))
    url='https://vulkan.gpuinfo.org/api/internal/reports.php?'+urllib.parse.urlencode(p)
    req=urllib.request.Request(url,headers={'User-Agent':'Mozilla/5.0 (X11; Linux x86_64)','Accept':'application/json','X-Requested-With':'XMLHttpRequest'})
    return json.loads(urllib.request.urlopen(req,timeout=90).read().decode('utf-8','replace'))
strip=lambda s: re.sub(r'<[^>]+>','',str(s)).strip()
if __name__=='__main__':
    out=sys.argv[1]; col=json.loads(sys.argv[2]); filt=json.loads(sys.argv[3]) if len(sys.argv)>3 else {}
    rows=[]; start=0
    while True:
        r=q(col,filt,100,start)
        d=r.get('data',[])
        for x in d:
            rid=re.search(r'id=(\d+)',str(x.get('device','')) + str(x.get('id','')))
            rows.append(dict(id=strip(x.get('id')),device=strip(x.get('device')),driver=strip(x.get('driver')),api=strip(x.get('api')),vendor=strip(x.get('vendor')),type=strip(x.get('devicetype')),os=strip(x.get('osname')),osver=strip(x.get('osversion')),arch=strip(x.get('osarchitecture')),rid=rid.group(1) if rid else None))
        print('start',start,'got',len(d),'total',r.get('recordsFiltered'),file=sys.stderr)
        start+=len(d)
        if not d or start>=int(r.get('recordsFiltered',0)) or start>3000: break
        time.sleep(1.0)
    json.dump(rows,open(out,'w'),indent=1)
    for x in rows: print(x['id'],'|',x['device'],'|',x['driver'],'|',x['api'],'|',x['os'],x['osver'],x['arch'])
