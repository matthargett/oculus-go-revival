import sys
want=set(sys.argv[2].split(',')); on=False; n=0; lim=int(sys.argv[3]) if len(sys.argv)>3 else 60
for l in open(sys.argv[1]):
    if l.startswith('####'):
        on=l.split()[1] in want; n=0
    if on and n<lim:
        sys.stdout.write(l[:100].rstrip()+'\n'); n+=1
