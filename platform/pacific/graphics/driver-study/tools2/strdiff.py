import sys,re,subprocess
def strs(p):
    d=open(p,'rb').read()
    return set(m.group().decode('latin1') for m in re.finditer(rb'[\x20-\x7e]{6,}',d))
names=sys.argv[1::2]; paths=sys.argv[2::2]
S=[strs(p) for p in paths]
KW=re.compile(r'chrome|angle|dawn|unity|unreal|ue4|oculus|\bvr\b|foveat|multiview|fdm|density|workaround|\bwa\b|disabl|fallback|falling back|lrz|binning|gmem|sysmem|direct render|resolve|unsupported|not supported|invalid|fail|error|assert|crash|corrupt|hang|timeout|preempt|cache|tile|subsampl|msaa|a5x|a530|a540|appname|app name|profile|blacklist|whitelist|game|engine|skqp|deqp|cts|gfxbench|antutu|fortnite|pubg|genshin|mapper|dma|ion|protected|sparse',re.I)
for i in range(1,len(S)):
    add=sorted(S[i]-S[i-1]); rem=sorted(S[i-1]-S[i])
    def wordy(x): return [s for s in x if ' ' in s.strip() or KW.search(s)]
    print('\n===== %s -> %s : +%d / -%d strings (showing keyword/wordy)'%(names[i-1],names[i],len(add),len(rem)))
    for s in wordy(add):
        if KW.search(s) and not re.match(r'^[_A-Za-z0-9]*E[vPKR]',s): print('  + '+s[:170])
    for s in wordy(rem):
        if KW.search(s) and not re.match(r'^[_A-Za-z0-9]*E[vPKR]',s): print('  - '+s[:170])
