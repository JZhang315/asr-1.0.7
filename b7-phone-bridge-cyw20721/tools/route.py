"""Rasterise the placed board, run router.cpp with several seeds in parallel, keep the first clean result."""
import pcbnew,os,re,subprocess,sys,math
from design import *
T=os.path.dirname(os.path.abspath(__file__)); K=os.environ.get('B7_OUT') or os.path.join(T,'..','kicad'); TMP=os.environ.get('B7_TMP','/tmp/b7route'); os.makedirs(TMP,exist_ok=True)
b=pcbnew.LoadBoard(f'{K}/{NAME}.kicad_pcb'); GR=.1; W=int(BW/GR)+1; H=int(BH/GR)+1
names=sorted({p.GetNetname() for p in b.GetPads() if p.GetNetname()}); idx={n:i+1 for i,n in enumerate(names)}; line=lambda n:n.startswith('L_')
cls=[2 if line(n) else 1 if n in('+5V','+3V3') else 0 for n in names]
HW=[.065,.065,.25,.25,.4]; CL=[.11,.11,.5,.11,.5]
own=[[[0]*(W*H) for l in(0,1)] for k in range(5)]
def block(k,l,i,n):
    o=own[k][l]; o[i]=n if o[i] in(0,n) else -1
for k in range(5):
    m=.25+HW[k]
    for y in range(H):
        for x in range(W):
            X,Y=x*GR,y*GR; bad=X<m or Y<m or X>BW-m or Y>BH-m
            if k in(2,4): bad|=Y<ISO[1]+HW[k]
            else: bad|=Y>ISO[0]-HW[k]
            if X<ANT[2]+HW[k]+.2 and Y<ANT[3]+HW[k]+.2: bad=True
            if bad: own[k][0][y*W+x]=own[k][1][y*W+x]=-1
for a in NOTOP+NOBOT:      # no tracks here; under J3 also not on the bottom layer, so that the ground stays closed
    for k in(0,1,3):
        r=HW[k]+.12
        for y in range(int((a[1]-r)/GR),int((a[3]+r)/GR)+2):
            for x in range(int((a[0]-r)/GR),int((a[2]+r)/GR)+2):
                if a[0]-r<x*GR<a[2]+r and a[1]-r<y*GR<a[3]+r:
                    own[k][0][y*W+x]=-1
                    if a in NOBOT: own[k][1][y*W+x]=-1
def raster(poly):
    bb=poly.BBox(); out=[]
    for y in range(max(0,int(bb.GetTop()/1e5)),min(H,int(bb.GetBottom()/1e5)+2)):
        for x in range(max(0,int(bb.GetLeft()/1e5)),min(W,int(bb.GetRight()/1e5)+2)):
            if poly.Contains(pcbnew.VECTOR2I(x*100000,y*100000)): out.append(y*W+x)
    return out
pads=[]
for p in b.GetPads():
    if not p.GetLayerSet().Contains(pcbnew.F_Cu) and not p.GetLayerSet().Contains(pcbnew.B_Cu): continue
    n=p.GetNetname(); th=p.GetAttribute()!=pcbnew.PAD_ATTRIB_SMD; ls=[l for l,L in((0,pcbnew.F_Cu),(1,pcbnew.B_Cu)) if p.GetLayerSet().Contains(L)]
    for k in (range(5) if not n else (2,4) if line(n) else (0,3)):
        c=.25 if p.GetAttribute()==pcbnew.PAD_ATTRIB_NPTH else max(CL[k],(.5 if line(n) or n in HVN else .15 if n in PRE else .11),p.GetLocalClearance()/1e6,p.GetParent().GetLocalClearance()/1e6)
        ps=pcbnew.SHAPE_POLY_SET(); p.TransformShapeToPolygon(ps,ls and (pcbnew.F_Cu if 0 in ls else pcbnew.B_Cu),pcbnew.FromMM(HW[k]+c+.011),pcbnew.FromMM(.005))
        for i in raster(ps):
            for l in ls: block(k,l,i,idx.get(n,-1) if n else -1)
    if not th:   # no vias inside solder pads, even on the same net
        for kk in(3,4):
            ps=pcbnew.SHAPE_POLY_SET(); p.TransformShapeToPolygon(ps,pcbnew.F_Cu if 0 in ls else pcbnew.B_Cu,pcbnew.FromMM(HW[kk]+.02),pcbnew.FromMM(.005))
            for i in raster(ps): own[kk][0][i]=-1
    if n and n!='GND' and n not in PRE and (p.GetParent().GetReference(),p.GetNumber()) not in HAND:
        ps=pcbnew.SHAPE_POLY_SET(); p.TransformShapeToPolygon(ps,pcbnew.F_Cu if 0 in ls else pcbnew.B_Cu,0,pcbnew.FromMM(.005))
        ce=raster(ps); assert ce,(p.GetParent().GetReference(),p.GetNumber()); pads.append((idx[n],2 if len(ls)==2 else ls[0],ce))
g=idx['GND']
for t in b.GetTracks():
    via=t.GetClass()=='PCB_VIA'; a,z=t.GetStart(),t.GetEnd(); r0=t.GetWidth()/2e6
    ax,ay,zx,zy=a.x/1e6,a.y/1e6,z.x/1e6,z.y/1e6
    for k in (2,4) if line(t.GetNetname()) else (0,3):
        r=r0+HW[k]+max(CL[k],.5 if t.GetNetname() in HVN else .15 if t.GetNetname() in PRE else .11)+.015
        for y in range(max(0,int((min(ay,zy)-r)/GR)),min(H,int((max(ay,zy)+r)/GR)+2)):
            for x in range(max(0,int((min(ax,zx)-r)/GR)),min(W,int((max(ax,zx)+r)/GR)+2)):
                X,Y=x*GR,y*GR; L=(zx-ax)**2+(zy-ay)**2; q=0 if L==0 else max(0,min(1,((X-ax)*(zx-ax)+(Y-ay)*(zy-ay))/L))
                if math.hypot(X-ax-q*(zx-ax),Y-ay-q*(zy-ay))<r:
                    for l in((0,1) if via else (0,) if t.GetLayer()==pcbnew.F_Cu else (1,)): block(k,l,y*W+x,idx.get(t.GetNetname(),g))
own[1]=own[0]      # classes 0 and 1 use the same track width
with open(TMP+'/in.txt','w') as f:
    f.write(f'{W} {H} {len(names)}\n'+' '.join(map(str,cls))+'\n')
    for k in range(5):
        for l in(0,1): f.write(' '.join(map(str,own[k][l]))+'\n')
    f.write(f'{len(pads)}\n'+''.join(f'{n} {l} {len(c)} '+' '.join(map(str,c))+'\n' for n,l,c in pads))
subprocess.run(['g++','-O3','-march=native','-std=c++14','-w','-o',TMP+'/router',T+'/router.cpp'],check=True)
lim=sys.argv[1] if len(sys.argv)>1 else '10'
ps=[(s,subprocess.Popen([TMP+'/router',TMP+'/in.txt',f'{TMP}/out{s}.txt',lim,str(s)],stderr=subprocess.PIPE,text=True)) for s in range(1,int(os.environ.get("SEEDS","20"))+1)]
res=[]
for s,p in ps:
    e=p.communicate()[1]; m=re.search(r'iterations (\d+) conflicted nets (\d+) no-path (\d+)',e); res.append((int(m[2])+100*int(m[3]),os.path.getsize(f'{TMP}/out{s}.txt'),s)); 
    if s<=3: print('seed',s,re.sub(r'net (\d+)',lambda q:'net '+names[int(q[1])-1],e.strip()).replace('\n','; ')[:500])
res.sort(); print('conflicts by seed',[(s,c) for c,_,s in res]); clean=[s for c,_,s in res if c==0]
best=int(os.environ.get('SEED',0)) or res[0][2]; open(TMP+'/clean.txt','w').write(' '.join(map(str,clean)))
