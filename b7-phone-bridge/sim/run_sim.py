#!/usr/bin/env python3
"""ngspice checks of the transformerless (optocoupler) line interface. All cases run in parallel."""
import subprocess, re, os, tempfile, math
from concurrent.futures import ThreadPoolExecutor
MODELS = """
.model DB D(Is=1e-9 N=1.8 Rs=0.05 BV=600)
.model QN NPN(Is=2e-14 BF=100 VAF=80 RE=0.1 RC=0.2)
.model DZ18 D(Is=1e-14 N=1 BV=20 IBV=1m Rs=0.5)
.model LED D(Is=1e-14 N=1.75 Rs=2)
* phototransistor: Ic = CTR(If)*If, CTR falls at low current like the real part, 15 kHz bandwidth, Early effect 100 V
.subckt OPTO a k c e ctr=2
D1 a s LED
V1 s k 0
B1 0 x I={ctr}*i(V1)*(1.25*max(i(V1),0)/(max(i(V1),0)+1.2m))*1m/1m
R1 x 0 1k
C1 x 0 10.6n
B2 c e I=max(v(x),0)/1k*(1+v(c,e)/100)*tanh(max(v(c,e),0)/0.15)
.ends
* op-amp: 1 MHz, output stays between ground and its supply, supply current = 0.2 mA + output current
.subckt OPA p n o vs
G1 0 x p n 1m
R1 x 0 100meg
C1 x 0 159p
B1 o1 0 V=0.02+(v(vs)-0.04)/(1+exp(-(v(x)-v(vs)/2)*4/v(vs)))
V2 o1 o2 0
R2 o2 o 20
B2 vs 0 I=0.1m+max(-i(V2)*(-1),0)
.ends
"""
CIRCUIT = """
* ---- line side ----
RPTC tip t1 8
RMOS t1 t2 25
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
C5 lp z 10u
R40 z ln 820
R41 lp la 3.3k
R45 txe ln 100
R46 txe hy 1k
C48 hy la 10u
XU7 la ln v33 rxe OPTO ctr={c7}
XU6 leda ledk lp txe OPTO ctr={c6}
RGL ln 0 100meg
* ---- USB side ----
V33 v33 0 {vdd}
* the voice supply VA comes from a pin of the chip (about 40 ohm)
RVA v33 va 40
C23 va 0 100n
VCMP dacp cm {dacp}
VCMN dacn cm {dacn}
VCM cm 0 1.2
R32 dacp fp 1k
R31 dacn fn 1k
C21 fp fn 1.5n
R33 fn dn 22k
R34 fp dp 22k
R35 dn ledk 2.2k
R36 dp vb 2.2k
R22 va vb 5.6k
R23 vb 0 1k
C22 vb 0 10u
XA dp dn leda va OPA
R37 ledk 0 220
R38 rxe 0 330
C24 rxe rxp 100n
R9 rxp vm 100k
R24 va vm 10k
R25 vm 0 10k
C25 vm 0 4.7u
XB rxp rxn rxo va OPA
R11 rxn rxo 10k
R12 rxn rg 2k
C26 rg 0 2.2u
R21 rxo rxf 1k
C7 rxf adc 2.2u
RIN adc 0 23k
"""
def ng(body):
    with tempfile.TemporaryDirectory() as d:
        p=os.path.join(d,'a.cir'); open(p,'w').write(body); r=subprocess.run(['ngspice','-b',p],capture_output=True,text=True,timeout=55); return r.stdout+r.stderr
val=lambda o:[float(x) for x in re.findall(r'^\S*(?:v|i|thd)\S* = ([-\d.e+]+)',o,re.M|re.I)]
VDD=3.3
def ckt(c6,c7,p='dc 0',n='dc 0',vdd=None): return MODELS+CIRCUIT.replace('{vdd}',str(vdd or VDD)).replace('{c6}',str(c6)).replace('{c7}',str(c7)).replace('{dacp}',p).replace('{dacn}',n)
def dc(a):
    i,c=a; o=ng("* dc\n"+ckt(c,c)+f"IF 0 tip {i}\nRr ring 0 0.001\n.control\nop\nprint v(tip) v(lp,ln) v(rxe) v(leda) v(rxo) v(ledk)\n.endc\n.end\n"); return i,c,val(o)
Z={'600':'RZ x z0 600','900':'RZ x z0 900','CN':'RZ x y 200\nRY y z0 680\nCY y z0 100n','EU':'RZ x y 270\nRY y z0 750\nCY y z0 150n'}
def ac(a):
    mode,z,c,i,f=a; t='dc 0 ac 0.5' if mode=='tx' else 'dc 0'; u='dc 0 ac -0.5' if mode=='tx' else 'dc 0'
    o=ng("* ac\n"+ckt(c,c,t,u)+f"IF 0 tip {i}\nRr ring 0 0.001\nCF tip x 1\n{Z[z]}\nVZ z0 0 dc 0 ac {int(mode=='rx')}\n.control\nac lin 1 {f} {f}\nprint vdb(adc) vdb(tip) vr(tip) vi(tip)\n.endc\n.end\n"); return a,val(o)
def thd(a):
    mode,c,i,amp=a
    if mode=='tx': p,n=f'sin(0 {amp/2} 1k)',f'sin(0 {-amp/2} 1k)'; vz='dc 0'; node='tip'
    else: p=n='dc 0'; vz=f'sin(0 {2*amp} 1k)'; node='adc'
    o=ng("* thd\n"+ckt(c,c,p,n)+f"IF 0 tip {i}\nRr ring 0 0.001\nCF tip x 20m\nRZ x z0 600\nVZ z0 0 {vz}\n.options reltol=1e-4 method=gear\n.control\ntran 5u 60m 50m\nfourier 1k v({node})\nmeas tran vpp pp v({node})\n.endc\n.end\n")
    m=re.search(r'THD:\s*([\d.e+-]+)',o); q=re.search(r'vpp\s*=\s*([\d.e+-]+)',o); return a,float(m[1]) if m else None,float(q[1]) if q else None
def ring(a):
    v,f=a; o=ng("* ring\n"+MODELS+f"VR tip 0 dc 48 sin(48 {v*math.sqrt(2)} {f})\nRL tip t1 600\nC1 t1 a 100n\nR1 a c 22k\nVS c d 0\nDL1 d 0 LED\nDL2 0 d LED\n.control\ntran 0.1m 0.5 0.3\nmeas tran ipk max i(VS)\n.endc\n.end\n"); m=re.search(r'ipk\s*=\s*([-\d.e+]+)',o); return v,f,float(m[1])
def plug(a):
    r,l=a; o=ng(f"* USB plug-in: 5.25 V source, cable {l} uH + 0.1 ohm, C47 10 uF (4 uF left at 5 V)\nV1 s 0 pulse(0 5.25 1u 10n 10n 1 2)\nR0 s a 0.1\nL1 a b {l}u\nR42 b c {r}\nC47 c 0 4u\n.control\ntran 5n 60u\nmeas tran vpk max v(c)\n.endc\n.end\n"); m=re.search(r'vpk\s*=\s*([-\d.e+]+)',o); return r,l,float(m[1])
CID="""
.model DC D(Is=4e-9 N=1.9 Cjo=1.5p BV=100)
C49 tipf cta {ct}p
C50 ring ctb {cr}p
R47 cta cin 2.2meg
R48 ctb cip {r48}
D1 0 cin DC
D2 cin vc DC
D3 0 cip DC
D4 cip vc DC
R49 cin co 100k
C56 cin co 22p
R50 cip cvm 101k
V33 v33 0 {vdd}
RVC v33 vc 40
R51 vc cvm 100k
R52 cvm 0 100k
C54 cvm 0 1u
C55 vc 0 100n
XU9 cip cin co vc OPA
R53 co ca 10k
C53 ca adc 22n
R21 adc rxf 1k
C7 rxf rxo 2.2u
RU5 rxo 0 12k
C8 adc 0 1n
RIN adc 0 23k
"""
def cid(a):         # caller number path. kind: line signal, hum between line and USB (C 10 %, R 1 % different), ringing + hum, pulse
    kind,x=a; m=lambda o:[float(q) for q in re.findall(r'^(?:vdb\(\w+\)|\w)\s+=\s+([-\d.e+]+)',o,re.M)]
    c=MODELS+CID.replace('{ct}','494' if kind!='line' else '470').replace('{cr}','446' if kind!='line' else '470').replace('{r48}','2.178meg' if kind!='line' else '2.2meg').replace('{vdd}',str(x if kind=='ring' else 3.3))
    if kind=='line': s=f"VD tipf cmn dc 0 ac 0.5\nVE cmn ring dc 0 ac 0.5\nRC cmn 0 1meg\n.control\nac lin 1 {x} {x}\nprint vdb(adc)\n"
    if kind=='hum': s=f"VD tipf 0 dc 0 ac 1\nVE ring 0 dc 0 ac 1\n.control\nac lin 1 {x} {x}\nprint vdb(adc)\n"
    if kind=='ring': s="VDC a cmn dc 48\nVR tipf a sin(0 127 25)\nVRG ring cmn 0\nVC cmn 0 sin(0 85 50)\n.control\ntran 20u 0.3 0.1 20u\nmeas tran a max v(co)\nmeas tran b min v(co)\n"
    if kind=='pulse': s=f"VDC tipf cmn dc 48\nVRG ring cmn 0\nVC cmn 0 pulse(0 {x} 10u 1.2u 1.2u 50u 1)\n.control\ntran 20n 200u\nmeas tran a max v(cin)\nmeas tran b min v(cin)\n"
    return a,m(ng("* caller number\n"+c+s+".endc\n.end\n"))
if __name__=='__main__':
  with ThreadPoolExecutor(4) as ex:
    print("OFF-HOOK DC  CTR  I(mA)  V tip-ring  V line side  RX emitter V  LED drive V  RX out V  TX LED mA")
    for i,c,v in ex.map(dc,[(i,c) for c in(1.3,2.6) for i in(.018,.025,.035,.05,.08)]): print(f"            {c:4} {i*1e3:6.0f} {v[0]:9.2f} {v[1]:12.2f} {v[2]:12.2f} {v[3]:12.2f} {v[4]:10.2f} {v[5]/220*1e3:9.2f}")
    print("AUDIO (25 mA)  CTR line  f(Hz)  TX DAC->line dB  RX line->ADC dB  echo DAC->ADC dB  return loss dB  separation dB")
    F=(300,1000,3400); K=[(c,z,f) for c in(1.3,2.6) for z in('600','900','CN','EU') for f in F]
    A=dict(ex.map(ac,[(m,z,c,.025,f) for m in('tx','rx') for c,z,f in K]))
    for c,z,f in K:
        t=A[('tx',z,c,.025,f)]; r=A[('rx',z,c,.025,f)]; zl={'600':600,'900':900,'CN':200+1/(1/680+2j*math.pi*f*1e-7),'EU':270+1/(1/750+2j*math.pi*f*1.5e-7)}[z]; vt=complex(r[2],r[3]); zin=zl*vt/(1-vt); rl=-20*math.log10(abs((zin-complex(zl).conjugate())/(zin+zl)))
        print(f"               {c:4} {z:4} {f:6} {t[1]:13.1f} {r[0]-r[1]:15.1f} {t[0]:16.1f} {rl:16.1f} {(r[0]-r[1])-(t[0]-t[1]):14.1f}")
    for VDD in(3.3,3.1):
     print(f"--- supply of the chip {VDD} V ({'normal' if VDD>3.2 else 'battery nearly empty'})")
     print("DISTORTION  dir  CTR  loop mA   test level   THD %   output Vpp")
     for a,t,v in ex.map(thd,[('tx',c,i,2.0) for c in(1.3,2.6) for i in(.02,.05)]+[('rx',c,i,.35) for c in(1.3,2.6) for i in(.02,.05)]): print(f"            {a[0]}  {a[1]:4} {a[2]*1e3:6.0f} {a[3]:10.2f} Vpk {t if t is None else round(t,2)!s:>8} {v if v is None else round(v,2)!s:>8}")
    print("RING DETECT  Vrms  Hz  LED peak(mA)  (need >=0.35)")
    for v,f,i in ex.map(ring,[(40,20),(75,25),(90,25),(90,50)]): print(f"             {v:4} {f:3} {i*1e3:8.2f}")
    print("USB PLUG-IN  R42 ohm  cable uH  highest charger input voltage (limit 5.5 V)")
    for r,l,v in ex.map(plug,[(.02,1),(1,.5),(1,1),(1,2)]): print(f"             {r:7} {l:9} {v:10.2f}" + ('   <- without R42' if r<.1 else ''))
    F=(50,150,697,1200,1700,2200); R=dict(ex.map(cid,[(k,f) for k in('line','hum') for f in F]+[('ring',3.3),('ring',3.0),('pulse',1500)]))
    print("CALLER NUMBER PATH  f(Hz)  line->ADC dB  mains hum->ADC dB (parts at their tolerance limits)")
    for f in F: print(f"             {f:6} {R[('line',f)][0]:12.1f} {R[('hum',f)][0]:14.1f}")
    for v in(3.3,3.0): print(f"             ringing 90 V + hum 60 V, supply {v} V: amplifier output {R[('ring',v)][1]:.2f} to {R[('ring',v)][0]:.2f} V (must stay between 0 and the supply)")
    print(f"             1500 V pulse: amplifier input {R[('pulse',1500)][1]:.1f} to {R[('pulse',1500)][0]:.1f} V (limit -0.2 to 5.7 V, short)")
