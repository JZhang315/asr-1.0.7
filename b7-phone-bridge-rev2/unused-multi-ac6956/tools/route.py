"""Turn the placed board into obstacle maps, run router.cpp with many seeds at the same time, list the clean results."""
import pcbnew,os,re,subprocess,sys,math
import numpy as np
from design import *
T=os.path.dirname(os.path.abspath(__file__)); K=os.environ.get('B7_OUT') or os.path.join(T,'..','kicad'); TMP=os.environ.get('B7_TMP','/tmp/b7route'); os.makedirs(TMP,exist_ok=True)
b=pcbnew.LoadBoard(f'{K}/{NAME}.kicad_pcb'); GR=.1; W=int(round(BW/GR))+1; H=int(round(BH/GR))+1
names=sorted({p.GetNetname() for p in b.GetPads() if p.GetNetname()}); idx={n:i+1 for i,n in enumerate(names)}; line=lambda n:n.startswith('L_')
cls=[2 if line(n) else -1 if n in PLANE or n.startswith(PREFIX) else 1 if n in WIDE else 0 for n in names]
HW=[.065,.175,.25,.25,.4]; CL=[.11,.11,.5,.11,.5]; EPS=.003
xs=np.arange(W)*GR; ys=np.arange(H)*GR; XX,YY=np.meshgrid(xs,ys); own=np.zeros((5,2,H,W),np.int16)
def block(k,l,sl,m,n):
    o=own[k,l][sl]; o[m]=np.where((o[m]==0)|(o[m]==n),n,-1)
def win(x0,y0,x1,y1): return slice(max(0,int(math.floor(y0/GR))),min(H,int(math.ceil(y1/GR))+1)),slice(max(0,int(math.floor(x0/GR))),min(W,int(math.ceil(x1/GR))+1))
def rectd(sl,r): return np.hypot(np.maximum(np.maximum(r[0]-XX[sl],XX[sl]-r[2]),0),np.maximum(np.maximum(r[1]-YY[sl],YY[sl]-r[3]),0))
def segd(sl,a,z):
    L=(z[0]-a[0])**2+(z[1]-a[1])**2; t=0 if L==0 else np.clip(((XX[sl]-a[0])*(z[0]-a[0])+(YY[sl]-a[1])*(z[1]-a[1]))/L,0,1); return np.hypot(XX[sl]-a[0]-t*(z[0]-a[0]),YY[sl]-a[1]-t*(z[1]-a[1]))
for k in range(5):
    m=.25+HW[k]+EPS; bad=(XX<m)|(YY<m)|(XX>BW-m)|(YY>BH-m)
    bad|=(YY<ISO[1]+HW[k]) if k in(2,4) else (YY>ISO[0]-HW[k]); own[k,:,bad]=-1
for ar,ly in[(a,(0,)) for a in NOTOP]+[(a,(1,)) for a in NOBOT]+[(a,(0,1)) for a in J3KEEPS+NOGND]:
    for k in(0,1,3):
        r=HW[k]+.12; m=(XX>ar[0]-r)&(XX<ar[2]+r)&(YY>ar[1]-r)&(YY<ar[3]+r)
        for l in ly: own[k,l][m]=-1
def polyd(p,l,infl):                      # odd shapes: raster of the inflated polygon
    ps=pcbnew.SHAPE_POLY_SET(); p.TransformShapeToPolygon(ps,l,pcbnew.FromMM(infl),pcbnew.FromMM(.005)); q=ps.BBox(); sl=win(q.GetLeft()/1e6,q.GetTop()/1e6,q.GetRight()/1e6,q.GetBottom()/1e6)
    return sl,np.array([[ps.Contains(pcbnew.VECTOR2I(int(round(x*1e6)),int(round(y*1e6)))) for x in xs[sl[1]]] for y in ys[sl[0]]],bool)
pads=[]
for p in b.GetPads():
    ls=[l for l,L in((0,pcbnew.F_Cu),(1,pcbnew.B_Cu)) if p.GetLayerSet().Contains(L)]
    if not ls: continue
    n=p.GetNetname(); th=p.GetAttribute()!=pcbnew.PAD_ATTRIB_SMD; odd=p.GetShape()==pcbnew.PAD_SHAPE_CUSTOM or p.GetOrientationDegrees()%90; L0=pcbnew.F_Cu if 0 in ls else pcbnew.B_Cu
    q=p.GetBoundingBox(); r=(q.GetLeft()/1e6,q.GetTop()/1e6,q.GetRight()/1e6,q.GetBottom()/1e6); me=(p.GetParent().GetReference(),p.GetNumber())
    for k in(range(5) if not n else (2,4) if line(n) else (0,1,3)):
        c=.25 if p.GetAttribute()==pcbnew.PAD_ATTRIB_NPTH else max(CL[k],(.5 if line(n) else .15 if n.startswith(PREFIX) else .11),p.GetLocalClearance()/1e6,p.GetParent().GetLocalClearance()/1e6); d=HW[k]+c+EPS
        if odd: sl,m=polyd(p,L0,d)
        else: sl=win(r[0]-d,r[1]-d,r[2]+d,r[3]+d); m=rectd(sl,r)<d
        for l in ls: block(k,l,sl,m,idx[n] if n else -1)
    if not th:                              # no vias inside solder pads, even on the same net
        for k in(3,4): d=HW[k]+.02; sl=win(r[0]-d,r[1]-d,r[2]+d,r[3]+d); own[k,0][sl][rectd(sl,r)<d]=-1
    if n and cls[idx[n]-1]>=0 and me not in HAND:
        if odd: sl,m=polyd(p,L0,0)
        else: sl=win(*r); m=rectd(sl,r)<1e-9
        yy,xx=np.nonzero(m); ce=((yy+sl[0].start)*W+xx+sl[1].start).tolist(); assert ce,me; pads.append((idx[n],2 if len(ls)==2 else ls[0],ce))
for t in b.GetTracks():
    v=t.GetClass()=='PCB_VIA'; a,z=t.GetStart(),t.GetEnd(); a=(a.x/1e6,a.y/1e6); z=(z.x/1e6,z.y/1e6); n=t.GetNetname()
    for k in(2,4) if line(n) else (0,1,3):
        d=t.GetWidth()/2e6+HW[k]+max(CL[k],.15 if n.startswith(PREFIX) else .11)+EPS; sl=win(min(a[0],z[0])-d,min(a[1],z[1])-d,max(a[0],z[0])+d,max(a[1],z[1])+d); m=segd(sl,a,z)<d
        for l in((0,1) if v else (0,) if t.GetLayer()==pcbnew.F_Cu else (1,)): block(k,l,sl,m,idx[n])
for t in b.GetTracks():                    # hand-placed supply vias are the end points of these nets
    if t.GetClass()=='PCB_VIA' and t.GetNetname()=='VBAT':
        x,y=t.GetPosition().x/1e6,t.GetPosition().y/1e6; sl=win(x-.3,y-.3,x+.3,y+.3); yy,xx=np.nonzero(np.hypot(XX[sl]-x,YY[sl]-y)<.22); pads.append((idx['VBAT'],2,((yy+sl[0].start)*W+xx+sl[1].start).tolist()))
with open(TMP+'/in.txt','w') as f:
    f.write(f'{W} {H} {len(names)}\n'+' '.join(map(str,cls))+'\n')
    for k in range(5):
        for l in(0,1): f.write(' '.join(map(str,own[k,l].ravel().tolist()))+'\n')
    f.write(f'{len(pads)}\n'+''.join(f'{n} {l} {len(c)} '+' '.join(map(str,c))+'\n' for n,l,c in pads))
subprocess.run(['g++','-O3','-march=native','-std=c++14','-w','-o',TMP+'/router',T+'/router.cpp'],check=True)
lim=sys.argv[1] if len(sys.argv)>1 else '10'
ps=[(s,subprocess.Popen(['nice',TMP+'/router',TMP+'/in.txt',f'{TMP}/out{s}.txt',lim,str(s)],stderr=subprocess.PIPE,text=True)) for s in range(1,int(os.environ.get("SEEDS","20"))+1)]
res=[]
for s,p in ps:
    e=p.communicate()[1]; m=re.search(r'iterations (\d+) conflicted nets (\d+) no-path (\d+)',e); res.append((int(m[2])+100*int(m[3]),os.path.getsize(f'{TMP}/out{s}.txt'),s,re.sub(r'net (\d+)',lambda q:'net '+names[int(q[1])-1],e.strip()).replace('\n','; ')[:700]))
res.sort(); print('conflicts by seed',[(s,c) for c,_,s,_ in res]); print(res[0][3]); print(res[1][3] if len(res)>1 else '')
clean=[s for c,_,s,_ in res if c==0]; open(TMP+'/clean.txt','w').write(' '.join(map(str,clean)))
