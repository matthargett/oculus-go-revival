import sys
sys.path.insert(0,'tools2')
import gpuinfo_report2 as g
for p in sys.argv[1:]:
    r=g.parse(p); d=r['device']
    keys=['devicename','driverversion','apiversion','osversion','android.BuildID','android.BuildVersionIncremental','android.Manufacturer','android.ProductModel','android.Device','android.Product','android.BuildFingerprint','submissiondate','pipelineCacheUUID']
    kk={k.lower():v for k,v in d.items()}
    def f(n):
        for k,v in kk.items():
            if n.lower()==k or n.lower() in k: return v
        return ''
    rid=p.split('report_')[-1].split('.')[0]
    print(' | '.join([rid, f('ProductManufacturer') or f('Manufacturer'), f('ProductModel'), f('android.Device') or f('device'), 'drv '+f('driverVersion'), 'os '+f('osversion') if f('osversion') else '', 'BuildID '+f('BuildID'), 'incr '+f('BuildVersionIncremental'), 'exts %d'%len(r['dev_ext'])]))
