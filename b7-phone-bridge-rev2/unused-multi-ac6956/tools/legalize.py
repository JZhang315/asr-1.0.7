"""Move small parts by the least distance until no courtyards overlap; writes the new positions into design.py."""
import pcbnew,re,os,random,math
from design import *
K=os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','kicad'); b=pcbnew.LoadBoard(f'{K}/{NAME}.kicad_pcb')
FIX={'J1','J2','BT1','SW1','K1','U4','U6','U7','U10','C60','C61','U9','U15','R60','R61','U5'}|{p['ref'] for p in P if '(chip ' in p['desc'] and p['ref'][:2] not in('C7','C8','R5')}
box={}; pos={}; w={}
for f in b.GetFootprints():
    r=f.GetReference(); q=f.GetCourtyard(pcbnew.F_CrtYd).BBox(); c=f.GetPosition(); x,y=c.x/1e6,c.y/1e6
    if not q.GetWidth():
        q=f.GetBoundingBox(False,False)
    box[r]=[q.GetLeft()/1e6-x,q.GetTop()/1e6-y,q.GetRight()/1e6-x,q.GetBottom()/1e6-y]; pos[r]=[x,y]
    w[r]=0 if r in FIX or y>ISO[0] else 1 if r[0] in 'RC' and box[r][2]-box[r][0]<3.2 else .35
o0={r:tuple(p) for r,p in pos.items()}; G=.02
obst=list(NOGND)+[box_of(SITES[c][1],11.6,7.2,13.7,12.9) for c in SITES]
import numpy as np
R=list(pos); C=np.array([pos[r] for r in R]); O=C.copy(); B_=np.array([box[r] for r in R])+[-G,-G,G,G]; WT=np.array([w[r] for r in R],float); mvb=WT>0; I,J=np.triu_indices(len(R),1); keep=(WT[I]+WT[J])>0; I,J=I[keep],J[keep]; T=WT[I]+WT[J]; rng=np.random.default_rng(1)
for it in range(20000):
    k=max(0,.03*(1-it/2500)); C[mvb]+=(O[mvb]-C[mvb])*k; bad=0
    A=np.c_[C,C]+B_
    for q in obst:
        l1,r1,t1,d1=A[:,2]-q[0],q[2]-A[:,0],A[:,3]-q[1],q[3]-A[:,1]; h=mvb&(np.minimum(l1,r1)>0)&(np.minimum(t1,d1)>0); xs=np.minimum(l1,r1)<np.minimum(t1,d1)
        C[h&xs,0]+=np.where(l1<r1,-l1,r1)[h&xs]; C[h&~xs,1]+=np.where(t1<d1,-t1,d1)[h&~xs]; bad+=h.sum()
    A=np.c_[C,C]+B_
    C[mvb,0]+=(np.maximum(0,.35-A[:,0])-np.maximum(0,A[:,2]-BW+.35))[mvb]; C[mvb,1]+=(np.maximum(0,.35-A[:,1])-np.maximum(0,A[:,3]-ISO[0]+.55))[mvb]
    A=np.c_[C,C]+B_; l1=A[I,2]-A[J,0]; r1=A[J,2]-A[I,0]; t1=A[I,3]-A[J,1]; d1=A[J,3]-A[I,1]; mx=np.minimum(l1,r1); my=np.minimum(t1,d1); h=(mx>1e-4)&(my>1e-4)
    if h.any():
        bad+=h.sum(); i,j=I[h],J[h]; s=rng.uniform(.5,.7,h.sum()); x=mx[h]<my[h]; dx=np.where(x,np.where(l1[h]<r1[h],-l1[h],r1[h]),0)*s; dy=np.where(~x,np.where(t1[h]<d1[h],-t1[h],d1[h]),0)*s
        np.add.at(C,(i,0),dx*WT[i]/T[h]); np.add.at(C,(j,0),-dx*WT[j]/T[h]); np.add.at(C,(i,1),dy*WT[i]/T[h]); np.add.at(C,(j,1),-dy*WT[j]/T[h])
    if not bad and it>3000: break
    if it==3000: hist=bad; last=it
    if it>3000 and bad<hist: hist=bad; last=it
    if it>3000 and it-last>1500: break
if bad: print('  overlapping:',[(R[a],R[c]) for a,c in zip(I[h],J[h])][:20])
for r,c in zip(R,C): pos[r]=list(c)
print('steps',it,'still overlapping',bad)
src=open('design.py').read(); mv=[]
for p in P:
    r=p['ref']; d=math.dist(pos[r],o0[r])
    if d<.03: continue
    old=f"({p['pcb'][0]:g},{p['pcb'][1]:g})"; mv.append((round(d,2),r))
    src=src.replace('NUDGE={','NUDGE={'+f"'{r}':({pos[r][0]:.2f},{pos[r][1]:.2f}),",1) if 'NUDGE={' in src else src
open('design.py','w').write(src); print('moved',len(mv),sorted(mv)[-12:])
