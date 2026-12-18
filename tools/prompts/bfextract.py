# Extracts files from a LyN ABE bigfile by name substring: bfextract.py <bigfile> <outdir> <substr>...
import sys,os
sys.path.insert(0, os.path.dirname(__file__))
from bflist import entries
bf,out=sys.argv[1],sys.argv[2]; os.makedirs(out,exist_ok=True)
f=open(bf,'rb')
for idx,key,off,size,name in entries(bf):
    if key==0xfafafafa: continue
    if any(s.lower() in name.lower() for s in sys.argv[3:]):
        f.seek(off); data=f.read(size)
        open(os.path.join(out,"%08x_%s"%(key,name.replace('/','_'))),'wb').write(data)
        print("%08x %x %d %s"%(key,off,size,name))
