#!/bin/sh
set -e
D=${1:?OUT}
mkdir -p $D
T=$D/trace.txt
build/bin/akrun --rom build/disasm/rev1.sms --movie build/route16/e2/play.movie $(cat build/route16/e2/play.args) --frames 256990 --fast --trace $T > /dev/null 2>&1
awk '{s=$2%16; if(NR>1 && s!=p && $1>400) print $1; p=s}' $T | awk 'NR==1||$1-q>12{print} {q=$1}' > $D/ev.txt
F=""
for e in $(cat $D/ev.txt); do F="$F,$((e-6))-$((e+10))"; done
build/bin/akrun --rom build/disasm/rev1.sms --movie build/route16/e2/play.movie $(cat build/route16/e2/play.args) --frames 256900 --fast --warm 240 --gl --aspect 2.3333 --size 420x180 --art build/pack/alexkidd16.pack --out $D --shot ${F#,} > $D/log.txt 2>&1
python3 -I - "$D" <<'PY'
import sys, numpy as np
from PIL import Image
D=sys.argv[1]
def pic(f): return np.array(Image.open('%s/gl_%05d.png'%(D,f)).convert('RGB')).astype(int)
def d(p,q): return (np.abs(p-q).max(axis=2)>48).mean()*100
def flat(x):
    q=x.reshape(-1,3); _,n=np.unique(q,axis=0,return_counts=True); return n.max()/len(q)
def lum(x): return (x@[0.299,0.587,0.114]).mean()
def dom(x):
    q=x[::2,::2].reshape(-1,3); u,n=np.unique(q,axis=0,return_counts=True); k=n.argmax(); return n[k]/len(q), float(u[k]@[0.299,0.587,0.114])
def bright(ims,L,k):
    for n in (1,2,3):
        if k+n<len(ims) and min(L[k:k+n])>max(L[k-1],L[k+n])+30: return True
    a,b=dom(ims[k]),dom(ims[k-1])
    return a[0]>0.5 and a[1]>160 and not (b[0]>0.5 and abs(b[1]-a[1])<20)
for l in open(D+'/ev.txt'):
    e=int(l); fs=list(range(e-6,e+11)); ims=[pic(f) for f in fs]; fl=[flat(x) for x in ims]
    L=[lum(x) for x in ims]
    bad=[fs[k] for k in range(1,len(fs)-1) if (d(ims[k-1],ims[k])>3 and d(ims[k],ims[k+1])>3 and d(ims[k-1],ims[k+1])<d(ims[k-1],ims[k])/3) or fl[k]>max(fl[k-1],fl[k+1])+0.25 or bright(ims,L,k)]
    if bad:
        print('event %d: FLASH %s'%(e,bad))
        k=fs.index(bad[0]); im=Image.new('RGB',(420*3,180))
        for j,x in enumerate(ims[k-1:k+2]): im.paste(Image.fromarray(x.astype('uint8')),(j*420,0))
        im.save('%s/flash_%d.png'%(D,bad[0]))
print('events', sum(1 for _ in open(D+'/ev.txt')))
PY
