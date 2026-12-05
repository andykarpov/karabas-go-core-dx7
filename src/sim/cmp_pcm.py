#!/usr/bin/env python3
# cmp_pcm.py <golden.raw> <dexed.raw> [scale=8]: int16 LE mono; dexed samples / scale vs golden;
# best lag in -70..70 by correlation, SNR over the whole take, RMS per 1000 frames (with -v).
import sys, struct, math
def rd(p): d=open(p,'rb').read(); return list(struct.unpack('<%dh'%(len(d)//2), d))
g=rd(sys.argv[1]); sc=float(sys.argv[3]) if len(sys.argv)>3 and sys.argv[3]!="-v" else 8.0
d=[x/sc for x in rd(sys.argv[2])]
n=min(len(g),len(d))
best=None
for lag in range(-70,71):
    num=den1=den2=0.0
    for i in range(200,n-200):
        a=g[i]; b=d[i+lag]; num+=a*b; den1+=a*a; den2+=b*b
    c=num/math.sqrt(den1*den2+1e-9)
    if best is None or c>best[0]: best=(c,lag)
c,lag=best
err=sum((g[i]-d[i+lag])**2 for i in range(200,n-200)); sig=sum(g[i]**2 for i in range(200,n-200))
print("corr %.5f at lag %d, SNR %.1f dB"%(c,lag,10*math.log10(sig/(err+1e-9))))
if "-v" not in sys.argv: sys.exit(0)
B=1000
for s in range(0,n,B):
    rg=math.sqrt(sum(x*x for x in g[s:s+B])/B); rdx=math.sqrt(sum(x*x for x in d[s:s+B])/B)
    print("  frames %5d.. golden rms %7.1f dexed/8 rms %7.1f"%(s,rg,rdx))
