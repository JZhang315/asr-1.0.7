#!/usr/bin/env python3
"""ngspice checks of the line interface (all cases run in parallel)."""
import subprocess, re, os, tempfile, cmath, math
from concurrent.futures import ThreadPoolExecutor
MODELS = """
.model DB D(Is=1e-9 N=1.8 Rs=0.05 BV=600)
.model QN NPN(Is=2e-14 BF=100 VAF=80 RE=0.1 RC=0.2)
.model DZ18 D(Is=1e-14 N=1 BV=20 IBV=1m Rs=0.5)
.model LED D(Is=1e-14 N=1.75 Rs=2)
"""
# line side: PTC 8R, PhotoMOS 25R, bridge MB6S, gyrator Q1, clamp D2, dry transformer
LINE = """
RPTC tip t1 8
RMOS t1 t2 {rmos}
DB1 t2 lp DB
DB2 ring lp DB
DB3 ln t2 DB
DB4 ln ring DB
R4 lp b 4.7k
R5 b ln 3.3k
C4 b ln 22u
Q1 lp b e QN
R6 e ln 22
D2 ln lp DZ18
C5 lp p1 10u
RP p1 p2 115
LLEAK p2 p3 6m
LMAG p3 ln 3.8
RSH p3 ln 7500
E1 s1 sb p3 ln 1
F1 p3 ln E1 -1
RS s1 sa 115
* --- low-voltage side: op-amps modelled with 1 MHz bandwidth, 100 dB gain ---
R7 txo sa {rm}
C20 sb 0 22u
R32 dacp fp 1k
R31 dacn fn 1k
C21 fp fn 1.5n
R33 fn dn 10k
R34 fp dp 10k
R35 dn txo 10k
R36 dp 0 10k
XA dp dn txo OPA
R9 sa rxp 3.3k
R10 rxp 0 {rx}
R12 txo rxn {rx}
R11 rxn rxo 3.3k
XB rxp rxn rxo OPA
R21 rxo rxf 1k
C7 rxf mp 2.2u
C8 mp 0 1n
RIN mp 0 23k
VMN mn 0 0
RGL ln 0 100meg
VOP dacp 0 dc 0 ac {txp}
VON dacn 0 dc 0 ac {txn}
.subckt OPA p n o
G1 0 x p n 1m
R1 x 0 100meg
C1 x 0 159p
E1 o1 0 x 0 1
R2 o1 o 20
.ends
"""
def ng(body):
    with tempfile.TemporaryDirectory() as d:
        p=os.path.join(d,'a.cir'); open(p,'w').write(body)
        r=subprocess.run(['ngspice','-b',p],capture_output=True,text=True,timeout=50)
        return r.stdout+r.stderr
def dc(i):
    b="* dc\n"+MODELS+LINE.format(rmos=25,rm=360,rx='4.7k',txp=0,txn=0)+f"\nI1 0 tip {i}\nRr ring 0 0.001\n.op\n.control\nop\nprint v(tip)-v(ring) v(lp)-v(ln)\n.endc\n.end\n"
    b=b.replace('RGL ln 0 100meg','')
    o=ng(b); v=[float(x) for x in re.findall(r'^v\S* = ([-\d.e+]+)',o,re.M|re.I)]; return i,v
def ac(mode,z,rx,f):
    # feed 25 mA; line impedance z: '600' or 'CN' (200+680||100n)
    zl={'600':'RZ x z0 600','CN':'RZ x y 200\nRY y z0 680\nCY y z0 100n'}[z]
    tx=0.5 if mode=='tx' else 0
    b="* ac\n"+MODELS+LINE.format(rmos=25,rm=360,rx=rx,txp=tx,txn=-tx)
    b+=f"\nIF 0 tip dc 25m\nRr ring 0 0.001\nCF tip x 1\n{zl}\nVZ z0 0 dc 0 ac {1 if mode=='rx' else 0}\n"
    b=b.replace('RGL ln 0 100meg','')
    b+=f".ac lin 1 {f} {f}\n.control\nac lin 1 {f} {f}\nprint vdb(mp) vdb(tip) vr(tip) vi(tip)\n.endc\n.end\n"
    o=ng(b); return (mode,z,rx,f),[float(x) for x in re.findall(r'^v\S* = ([-\d.e+]+)',o,re.M|re.I)]
def ring(v,f):
    b="* ring\n"+MODELS+f"""VR tip 0 dc 48 sin(48 {v*math.sqrt(2)} {f})
RL tip t1 600
C1 t1 a 100n
R1 a c 22k
DL1 c 0 LED
DL2 0 c LED
.tran 0.1m 0.5 0.3
.control
tran 0.1m 0.5 0.3
meas tran ipk max i(VS)
.endc
VS cc 0 0
.end
""".replace("DL1 c 0 LED\nDL2 0 c LED","VS c d 0\nDL1 d 0 LED\nDL2 0 d LED").replace("\nVS cc 0 0\n","\n")
    o=ng(b); m=re.search(r'ipk\s*=\s*([-\d.e+]+)',o); return v,f,float(m[1]) if m else None
with ThreadPoolExecutor(8) as ex:
    D=[ex.submit(dc,i) for i in (.018,.02,.035,.05,.08,.1)]
    F=(300,500,1000,2000,3400)
    A={}
    fs=[ex.submit(ac,m,z,'5.1k',f) for m in('tx','rx') for z in('600','CN') for f in F]
    R=[ex.submit(ring,*x) for x in((40,20),(75,25),(90,25),(90,50))]
    print("OFF-HOOK DC   I(mA)  V tip-ring  V after bridge  Q1+R6 power(W)")
    for d in D:
        i,v=d.result(); print(f"            {i*1e3:6.0f} {v[0]:10.2f} {v[1]:12.2f} {i*v[1]:14.2f}")
    for x in fs: k,v=x.result(); A[k]=v
    print("AUDIO  line   f(Hz)  TX->line(dB)  RX line->mic(dB)  TX->mic leak(dB)  hybrid loss(dB)  return loss(dB)")
    for z in('600','CN'):
        for f in F:
            t=A[('tx',z,'5.1k',f)]; r=A[('rx',z,'5.1k',f)]
            zl=600 if z=='600' else 200+1/(1/680+2j*math.pi*f*100e-9)
            vt=complex(r[2],r[3]); zin=zl*vt/(1-vt); rl=-20*math.log10(abs((zin-zl.conjugate() if z=='CN' else zin-600)/(zin+zl)))
            # transhybrid: (mic from TX per volt on line by TX) vs (mic from RX per volt on line by RX)
            hl=(r[0]-r[1])-(t[0]-t[1])
            print(f"       {z:4} {f:6} {t[1]:10.1f} {r[0]-r[1]:14.1f} {t[0]:16.1f} {hl:16.1f} {rl:15.1f}")
    print("RING DETECT  Vrms  Hz  LED peak(mA)  (need >=0.35 mA at worst-case 20% CTR with 47k pull-up)")
    for r in R:
        v,f,i=r.result(); print(f"             {v:4} {f:3} {i*1e3:8.2f}")
