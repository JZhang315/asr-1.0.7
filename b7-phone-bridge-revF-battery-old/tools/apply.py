"""Write one routed seed (SEED env) into the board."""
import pcbnew,os
from design import *
K=os.environ["B7_OUT"]; TMP=os.environ["B7_TMP"]; best=os.environ["SEED"]
b=pcbnew.LoadBoard(f"{K}/{NAME}.kicad_pcb"); names=sorted({p.GetNetname() for p in b.GetPads() if p.GetNetname()})
cls=[2 if n.startswith("L_") else 1 if n in("+5V","+3V3") else 0 for n in names]
nt=nv=0
for ln in open(f'{TMP}/out{best}.txt'):
    a=ln.split(); net=b.FindNet(names[int(a[0])-1]); w=[.13,.13,.5][cls[int(a[0])-1]]; q=[tuple(map(int,s.split(','))) for s in a[1:]]
    i=0
    while i<len(q)-1:
        P=lambda t:pcbnew.VECTOR2I(t[1]*100000,t[2]*100000)
        if q[i][0]!=q[i+1][0]:
            v=pcbnew.PCB_VIA(b); v.SetPosition(P(q[i])); d,h=(.8,.4) if w==.5 else (.5,.3); v.SetWidth(pcbnew.FromMM(d)); v.SetDrill(pcbnew.FromMM(h)); v.SetNet(net); b.Add(v); nv+=1; i+=1; continue
        j=i+1; d=(q[j][1]-q[i][1],q[j][2]-q[i][2])
        while j+1<len(q) and q[j+1][0]==q[i][0] and (q[j+1][1]-q[j][1],q[j+1][2]-q[j][2])==d: j+=1
        t=pcbnew.PCB_TRACK(b); t.SetStart(P(q[i])); t.SetEnd(P(q[j])); t.SetWidth(pcbnew.FromMM(w)); t.SetLayer(pcbnew.B_Cu if q[i][0] else pcbnew.F_Cu); t.SetNet(net); b.Add(t); nt+=1; i=j
pcbnew.SaveBoard(f'{K}/{NAME}.kicad_pcb',b); print('best seed',best,'segments',nt,'vias',nv)
