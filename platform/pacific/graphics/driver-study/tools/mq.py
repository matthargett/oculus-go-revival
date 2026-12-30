import sys,json,pickle
M=json.load(open(sys.argv[1])); A=pickle.load(open(sys.argv[2],'rb'))['funcs']; B=pickle.load(open(sys.argv[3],'rb'))['funcs']
for x in sys.argv[4:]:
    a=int(x,16)
    for fa_,f in A.items():
        if fa_<=a<fa_+f['size']:
            b=M['match'].get(hex(fa_))
            print(x,'old',hex(fa_),f['size'],f['name'],'->',b,B[int(b,16)]['size'] if b else None,M['how'].get(hex(fa_)),'identical' if hex(fa_) in M['ident'] else 'changed')
