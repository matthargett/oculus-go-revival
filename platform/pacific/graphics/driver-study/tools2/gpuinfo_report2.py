# parse saved gpuinfo displayreport page -> dict(device rows, device exts w/ rev, instance exts, features)
import sys,re,html,json
def txt(v): return html.unescape(re.sub(r'<[^>]+>','',v)).strip()
def parse(p):
    s=open(p,encoding='utf-8',errors='replace').read()
    out={}
    m=re.search(r"<table id='table_device'.*?</table>",s,re.S); dev={}
    if m:
        for k,v in re.findall(r"<td class='subkey'>(.*?)</td><td>(.*?)</td>",m.group(0),re.S): dev[txt(k)]=txt(v)
    out['device']=dev
    m=re.search(r"<table id='deviceextensions'.*?</table>",s,re.S)
    out['dev_ext']=re.findall(r"extension=(VK_[A-Za-z0-9_]+)'>[^<]*</a></td><td>r\.(\d+)",m.group(0)) if m else []
    m=re.search(r"<table id='deviceinstanceextensions'.*?</table>",s,re.S)
    out['inst_ext']=re.findall(r"instanceextension=(VK_[A-Za-z0-9_]+)'>[^<]*</a></td><td>r\.(\d+)",m.group(0)) if m else []
    # features: rows with class supported/unsupported
    feats={}
    for sec in ('features_core_10','features_core_11','features_extensions'):
        m=re.search(r"id='%s'.*?</table>"%sec,s,re.S)
        if m:
            for k,v in re.findall(r"<td class='subkey'>(.*?)</td><td class='(supported|unsupported)'>",m.group(0),re.S): feats.setdefault(sec,{})[txt(k)]=(v=='supported')
            # extension features carry the ext name in a third cell
            if sec=='features_extensions':
                feats[sec+'_raw']=[(txt(k),v,txt(e)) for k,v,e in re.findall(r"<td class='subkey'>(.*?)</td><td class='(supported|unsupported)'>.*?<td>(.*?)</td>",m.group(0),re.S)]
    out['features']=feats
    props={}
    for sec in ('properties_core_10','properties_core_11'):
        m=re.search(r"id='%s'.*?</table>"%sec,s,re.S)
        if m:
            for k,v in re.findall(r"<td class='subkey'>(.*?)</td><td>(.*?)(?:</td>|<td>)",m.group(0),re.S): props[txt(k)]=txt(v)
    out['props']=props
    return out
if __name__=='__main__':
    r=parse(sys.argv[1])
    if len(sys.argv)>2: json.dump(r,open(sys.argv[2],'w'),indent=1)
    d=r['device']
    for k,v in d.items(): print('%-34s %s'%(k,v))
    print('device extensions (%d):'%len(r['dev_ext']))
    for e,v in r['dev_ext']: print('  %-58s rev %s'%(e,v))
    print('instance extensions (%d):'%len(r['inst_ext']))
    for e,v in r['inst_ext']: print('  %-58s rev %s'%(e,v))
    f=r['features']
    for sec in ('features_core_10','features_core_11'):
        if sec in f: print(sec,'supported:',' '.join(k for k,v in f[sec].items() if v)); print(sec,'UNsupported:',' '.join(k for k,v in f[sec].items() if not v))
    if 'features_extensions_raw' in f:
        print('extension features:'); 
        for k,v,e in f['features_extensions_raw']: print('  %-45s %-11s %s'%(k,v,e))
    for k in ('maxImageDimension2D','maxPushConstantsSize','maxBoundDescriptorSets','maxPerStageDescriptorUniformBuffers','maxDescriptorSetUniformBuffers','maxColorAttachments','maxMultiviewViewCount','maxMultiviewInstanceIndex','subgroupSize','maxFramebufferLayers','maxSamplerAnisotropy','framebufferColorSampleCounts'):
        if k in r['props']: print('  prop %-40s %s'%(k,r['props'][k]))
