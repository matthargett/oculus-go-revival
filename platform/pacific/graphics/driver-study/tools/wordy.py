import sys,re
for l in open(sys.argv[1],errors='replace'):
    s=l.rstrip('\n')
    if len(s)<6: continue
    if not re.search(r'[A-Za-z]{4}',s): continue
    good=sum(c.isalnum() or c in ' _.-:%/,()' for c in s)/len(s)
    # reject high-entropy garbage: require vowel ratio and few case flips
    letters=[c for c in s if c.isalpha()]
    v=sum(c.lower() in 'aeiou' for c in letters)/max(1,len(letters))
    flips=sum(1 for a,b in zip(s,s[1:]) if a.isalpha() and b.isalpha() and a.islower() and b.isupper())
    if good>0.85 and 0.2<v<0.6 and flips<=max(2,len(s)//8) and not re.search(r'(.)\1{5}',s): print(s)
