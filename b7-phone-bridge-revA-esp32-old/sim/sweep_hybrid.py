#!/usr/bin/env python3
"""Sweep R7/R8 (rm) and R10/R12 (rx); report worst-case hybrid and return loss."""
import subprocess,sys,io,contextlib,math,re
from concurrent.futures import ThreadPoolExecutor
src=open('run_sim.py').read().split('with ThreadPoolExecutor(8)')[0]; exec(src)
def acr(mode,z,rm,rx,f):
    zl={'600':'RZ x z0 600','CN':'RZ x y 200\nRY y z0 680\nCY y z0 100n'}[z]; tx=.5 if mode=='tx' else 0
    b="* ac\n"+MODELS+LINE.format(rmos=25,rm=rm,rx=rx,txp=tx,txn=-tx)
    b+=f"\nIF 0 tip dc 25m\nRr ring 0 0.001\nCF tip x 1\n{zl}\nVZ z0 0 dc 0 ac {int(mode=='rx')}\n"
    b=b.replace('RGL ln 0 100meg','')
    b+=f".ac lin 1 {f} {f}\n.control\nac lin 1 {f} {f}\nprint vdb(mp,mn) vdb(tip) vr(tip) vi(tip)\n.endc\n.end\n"
    return [float(x) for x in re.findall(r'^v\S* = ([-\d.e+]+)',ng(b),re.M|re.I)]
F=(300,600,1000,1800,2600,3400)
def case(a):
    rm,rx=a; out={}
    for z in('600','CN'):
        H=[];L=[]
        for f in F:
            t=acr('tx',z,rm,rx,f); r=acr('rx',z,rm,rx,f)
            zl=600 if z=='600' else 200+1/(1/680+2j*math.pi*f*1e-7); vt=complex(r[2],r[3]); zin=zl*vt/(1-vt)
            H.append((r[0]-r[1])-(t[0]-t[1])); L.append(-20*math.log10(abs((zin-complex(zl).conjugate())/(zin+zl))))
        out[z]=(min(H),sum(H)/len(H),min(L))
    return rm,rx,out
with ThreadPoolExecutor(12) as ex:
    for rm,rx,o in ex.map(case,[(m,x) for m in(180,220,270) for x in('4.7k','5.1k','5.6k','6.2k')]):
        print(rm,rx,'  '.join(f"{z}: hyb min {o[z][0]:.1f} avg {o[z][1]:.1f} RL min {o[z][2]:.1f}" for z in o))
