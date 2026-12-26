def qglhash(s):
    h=0
    for c in s.lower().encode():
        h=(c ^ (((h>>27)|(h<<5))&0xffffffff))&0xffffffff
    return h
if __name__=='__main__':
    import sys
    for s in sys.argv[1:]: print('%08x'%qglhash(s),s)
