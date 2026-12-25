"""Rasterise the placed board, run router.cpp with several seeds in parallel, keep the first clean result."""
import pcbnew,os,re,subprocess,sys,math
from design import *
T=os.path.dirname(os.path.abspath(__file__)); K=os.environ.get('B7_OUT') or os.path.join(T,'..','kicad'); TMP=os.environ.get('B7_TMP','/tmp/b7route'); os.makedirs(TMP,exist_ok=True)
b=pcbnew.LoadBoard(f'{K}/{NAME}.kicad_pcb'); GR=.1; W=int(BW/GR)+1; H=int(BH/GR)+1
names=sorted({p.GetNetname() for p in b.GetPads() if p.GetNetname()}); idx={n:i+1 for i,n in enumerate(names)}; line=lambda n:n.startswith('L_')
cls=[2 if line(n) else 1 if n in('+5V','+3V3') else 0 for n in names]
HW=[.075,.15,.25,.3,.4]; CL=[.13,.13,.5,.13,.5]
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
            if 1.4-HW[k]<X<14.6+HW[k] and Y<5.9+HW[k]: bad=True
            if bad: own[k][0][y*W+x]=own[k][1][y*W+x]=-1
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
    for k in range(5):
        c=.25 if p.GetAttribute()==pcbnew.PAD_ATTRIB_NPTH else max(CL[k],.5 if line(n) else .13)
        ps=pcbnew.SHAPE_POLY_SET(); p.TransformShapeToPolygon(ps,ls and (pcbnew.F_Cu if 0 in ls else pcbnew.B_Cu),pcbnew.FromMM(HW[k]+c+.017),pcbnew.FromMM(.005))
        for i in raster(ps):
            for l in ls: block(k,l,i,idx.get(n,-1) if n else -1)
    if not th:   # no vias inside solder pads, even on the same net
        for kk in(3,4):
            ps=pcbnew.SHAPE_POLY_SET(); p.TransformShapeToPolygon(ps,pcbnew.F_Cu if 0 in ls else pcbnew.B_Cu,pcbnew.FromMM(HW[kk]+.02),pcbnew.FromMM(.005))
            for i in raster(ps): own[kk][0][i]=-1
    if n and n!='GND':
        ps=pcbnew.SHAPE_POLY_SET(); p.TransformShapeToPolygon(ps,pcbnew.F_Cu if 0 in ls else pcbnew.B_Cu,0,pcbnew.FromMM(.005))
        ce=raster(ps); assert ce,(p.GetParent().GetReference(),p.GetNumber()); pads.append((idx[n],2 if len(ls)==2 else ls[0],ce))
g=idx['GND']
for t in b.GetTracks():
    via=t.GetClass()=='PCB_VIA'; a,z=t.GetStart(),t.GetEnd(); r0=t.GetWidth()/2e6
    ax,ay,zx,zy=a.x/1e6,a.y/1e6,z.x/1e6,z.y/1e6
    for k in range(5):
        r=r0+HW[k]+max(CL[k],.13)+.005
        for y in range(max(0,int((min(ay,zy)-r)/GR)),min(H,int((max(ay,zy)+r)/GR)+2)):
            for x in range(max(0,int((min(ax,zx)-r)/GR)),min(W,int((max(ax,zx)+r)/GR)+2)):
                X,Y=x*GR,y*GR; L=(zx-ax)**2+(zy-ay)**2; q=0 if L==0 else max(0,min(1,((X-ax)*(zx-ax)+(Y-ay)*(zy-ay))/L))
                if math.hypot(X-ax-q*(zx-ax),Y-ay-q*(zy-ay))<r:
                    for l in((0,1) if via else (0,)): block(k,l,y*W+x,g)
with open(TMP+'/in.txt','w') as f:
    f.write(f'{W} {H} {len(names)}\n'+' '.join(map(str,cls))+'\n')
    for k in range(5):
        for l in(0,1): f.write(' '.join(map(str,own[k][l]))+'\n')
    f.write(f'{len(pads)}\n'+''.join(f'{n} {l} {len(c)} '+' '.join(map(str,c))+'\n' for n,l,c in pads))
subprocess.run(['g++','-O2','-std=c++14','-w','-o',TMP+'/router',T+'/router.cpp'],check=True)
lim=sys.argv[1] if len(sys.argv)>1 else '10'
ps=[(s,subprocess.Popen([TMP+'/router',TMP+'/in.txt',f'{TMP}/out{s}.txt',lim,str(s)],stderr=subprocess.PIPE,text=True)) for s in range(1,13)]
res=[]
for s,p in ps:
    e=p.communicate()[1]; m=re.search(r'iterations (\d+) conflicted nets (\d+) no-path (\d+)',e); res.append((int(m[2])+100*int(m[3]),os.path.getsize(f'{TMP}/out{s}.txt'),s)); 
    if s==1 or 'no path' in e: print('seed',s,re.sub(r'net (\d+)',lambda q:'net '+names[int(q[1])-1],e.strip()).replace('\n','; ')[:300])
res.sort(); print('conflicts by seed',[(s,c) for c,_,s in res]); best=res[0][2]
nt=nv=0
for ln in open(f'{TMP}/out{best}.txt'):
    a=ln.split(); net=b.FindNet(names[int(a[0])-1]); w=[.15,.3,.5][cls[int(a[0])-1]]; q=[tuple(map(int,s.split(','))) for s in a[1:]]
    i=0
    while i<len(q)-1:
        P=lambda t:pcbnew.VECTOR2I(t[1]*100000,t[2]*100000)
        if q[i][0]!=q[i+1][0]:
            v=pcbnew.PCB_VIA(b); v.SetPosition(P(q[i])); d,h=(.8,.4) if w==.5 else (.6,.3); v.SetWidth(pcbnew.FromMM(d)); v.SetDrill(pcbnew.FromMM(h)); v.SetNet(net); b.Add(v); nv+=1; i+=1; continue
        j=i+1; d=(q[j][1]-q[i][1],q[j][2]-q[i][2])
        while j+1<len(q) and q[j+1][0]==q[i][0] and (q[j+1][1]-q[j][1],q[j+1][2]-q[j][2])==d: j+=1
        t=pcbnew.PCB_TRACK(b); t.SetStart(P(q[i])); t.SetEnd(P(q[j])); t.SetWidth(pcbnew.FromMM(w)); t.SetLayer(pcbnew.B_Cu if q[i][0] else pcbnew.F_Cu); t.SetNet(net); b.Add(t); nt+=1; i=j
pcbnew.SaveBoard(f'{K}/{NAME}.kicad_pcb',b); print('best seed',best,'segments',nt,'vias',nv); sys.exit(res[0][0]>0)
