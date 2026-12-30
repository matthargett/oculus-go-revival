# parse a saved gpuinfo displayreport page: device properties + extension list
import sys,re,html
def parse(p):
    s=open(p,encoding='utf-8',errors='replace').read()
    props={}
    # device table rows: <td class="subkey">Name</td><td>Value</td>
    for k,v in re.findall(r'<td[^>]*>\s*([A-Za-z ._]+?)\s*</td>\s*<td[^>]*>(.*?)</td>',s,re.S):
        v=html.unescape(re.sub(r'<[^>]+>','',v)).strip()
        if k.strip() in ('Name','Driver version','API version','Device type','Vendor','OS','Version','Architecture','Submitted by','Submitted at','Report version','Driver name','Driver info','devicename','driverversion','apiversion','Last update','Displayname','Type','deviceID','vendorID') and k.strip() not in props: props[k.strip()]=v
    exts=re.findall(r'listreports\.php\?extension=([A-Za-z0-9_]+)[^>]*>[^<]*</a>\s*</td>\s*<td[^>]*>\s*([^<\s]*)',s)
    if not exts:
        exts=[(e,'') for e in dict.fromkeys(re.findall(r'extension=(VK_[A-Za-z0-9_]+)',s))]
    return props,exts,s
if __name__=='__main__':
    for p in sys.argv[1:]:
        props,exts,s=parse(p)
        print('==',p); print(props); print(len(exts),'ext:',' '.join(e for e,_ in exts))
