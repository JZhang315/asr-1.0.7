"""Ground stitching vias and copper fill."""
import pcbnew,os,math
from design import *
K=os.environ.get('B7_OUT') or os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','kicad'); fn=f'{K}/{NAME}.kicad_pcb'; mm=pcbnew.FromMM
b=pcbnew.LoadBoard(fn); fill=lambda:pcbnew.ZONE_FILLER(b).Fill(b.Zones())
# widen the supply and converter tracks wherever the neighbours allow it
FAT={'+3V3':.4,'+5V':.5,'VBAT':.5,'BAT_N':.5,'CHG_IN':.4,'SYS':.5,'V12':.35,'VLX':.4,'VRF':.3,'VAC':.25,'VA':.3,'VMID':.25,'LEDA':.25,'LEDK':.25,'VB':.2}
def segd(p,q,a,z):      # distance between two segments, mm
    def pd(x,y,a,z):
        L=(z[0]-a[0])**2+(z[1]-a[1])**2; t=0 if L==0 else max(0,min(1,((x-a[0])*(z[0]-a[0])+(y-a[1])*(z[1]-a[1]))/L)); return math.hypot(x-a[0]-t*(z[0]-a[0]),y-a[1]-t*(z[1]-a[1]))
    def cr(a,b,c): return (b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0])
    if cr(p,q,a)*cr(p,q,z)<0 and cr(a,z,p)*cr(a,z,q)<0: return 0
    return min(pd(*p,a,z),pd(*q,a,z),pd(*a,p,q),pd(*z,p,q))
P2=lambda v:(v.x/1e6,v.y/1e6)
tr=[(P2(t.GetStart()),P2(t.GetEnd()),t.GetWidth()/2e6,t.GetNetname(),None if t.GetClass()=='PCB_VIA' else t.GetLayer()) for t in b.GetTracks()]
pb=[]
for q in b.GetPads():
    bb=q.GetBoundingBox(); th=q.GetAttribute()!=pcbnew.PAD_ATTRIB_SMD
    pb.append((bb.GetLeft()/1e6,bb.GetTop()/1e6,bb.GetRight()/1e6,bb.GetBottom()/1e6,q.GetNetname(),th,q.GetLocalClearance()/1e6 or q.GetParent().GetLocalClearance()/1e6))
def rd(a,z,r):          # segment to rectangle
    x0,y0,x1,y1=r[:4]
    if any(x0<=x<=x1 and y0<=y<=y1 for x,y in(a,z)): return 0
    c=[(x0,y0),(x1,y0),(x1,y1),(x0,y1)]
    return min(segd(a,z,c[i],c[(i+1)%4]) for i in range(4))
nf=0
for idx,t in enumerate(list(b.GetTracks())):
    if t.GetClass()!='PCB_TRACK' or t.GetNetname() not in FAT: continue
    a,z,_,n,l=tr[idx]; free=9
    for u in tr:
        if u[3]!=n and (u[4] is None or u[4]==l):
            free=min(free,segd(a,z,u[0],u[1])-u[2]-(.51 if u[3] in HVN else .17 if u[3] in PRE else .125))
    for r in pb:
        if r[4]!=n and (r[5] or l==pcbnew.F_Cu): free=min(free,rd(a,z,r)-max(.51 if r[4] in HVN else .17 if r[4] in PRE else .125,r[6]+.01))
    free=min(free,9 if min(a[0],z[0])>ANT[2]+.6 else min(a[1],z[1])-ANT[3]-.02, min(min(p[0],BW-p[0],p[1],BH-p[1]) for p in(a,z))-.27, ISO[0]-max(a[1],z[1])-.02)
    w=min(FAT[n],math.floor(2*free*100)/100)
    if w>t.GetWidth()/1e6+.01: t.SetWidth(mm(w)); tr[idx]=(a,z,w/2,n,l); nf+=1
print('widened supply tracks',nf)
fill()
gnd=b.FindNet('GND').GetNetCode(); Z={z.GetZoneName():z for z in b.Zones()}; n=0
holes=[(q.GetPosition(),q.GetDrillSize().x) for q in b.GetPads() if q.GetDrillSize().x]+[(q.GetPosition(),q.GetDrill()) for q in b.GetTracks() if q.GetClass()=='PCB_VIA']
smd=[q.GetBoundingBox() for q in b.GetPads() if q.GetAttribute()==pcbnew.PAD_ATTRIB_SMD]
for iy in range(8,int(ISO[0]*2)-1):
    for ix in range(2,int(BW*2)-1):
        x,y=ix*.5,iy*.5; p=pcbnew.VECTOR2I(mm(x),mm(y))
        if any((h.x-p.x)**2+(h.y-p.y)**2<mm(1.9)**2 for h,_ in holes): continue
        if not all(Z[z].HitTestFilledArea(l,pcbnew.VECTOR2I(p.x+mm(dx),p.y+mm(dy)),0) for z,l in(('GND_F',pcbnew.F_Cu),('GND_B',pcbnew.B_Cu)) for dx in(-.33,0,.33) for dy in(-.33,0,.33)): continue
        if any(bb.GetLeft()-mm(.35)<p.x<bb.GetRight()+mm(.35) and bb.GetTop()-mm(.35)<p.y<bb.GetBottom()+mm(.35) for bb in smd): continue
        v=pcbnew.PCB_VIA(b); v.SetPosition(p); v.SetDrill(mm(.3)); v.SetWidth(mm(.6)); v.SetNetCode(gnd); b.Add(v); holes.append((p,mm(.3))); n+=1
fill()
# join separated ground islands: union-find over copper outlines, add a via wherever it links two groups
def heal():
    P={'F':Z['GND_F'].GetFilledPolysList(pcbnew.F_Cu),'B':Z['GND_B'].GetFilledPolysList(pcbnew.B_Cu)}
    par={(l,i):(l,i) for l in P for i in range(P[l].OutlineCount())}
    def root(a):
        while par[a]!=a: a=par[a]
        return a
    def at(l,x,y,r=0):   # outline containing the point (and a ring of radius r)
        for i in range(P[l].OutlineCount()):
            if all(P[l].Contains(pcbnew.VECTOR2I(int(x+dx*r),int(y+dy*r)),i) for dx,dy in((0,0),(1,0),(-1,0),(0,1),(0,-1),(.71,.71),(-.71,.71),(.71,-.71),(-.71,-.71))): return (l,i)
    def touch(l,c,R):
        return {a for k in range(12) for a in [at(l,c.x+R*math.cos(k*math.pi/6),c.y+R*math.sin(k*math.pi/6))] if a}
    con=[(q.GetPosition(),q.GetWidth()/2-mm(.02)) for q in b.GetTracks() if q.GetClass()=='PCB_VIA' and q.GetNetCode()==gnd]
    con+=[(q.GetPosition(),max(q.GetSize().x,q.GetSize().y)/2+mm(.3)) for q in b.GetPads() if q.GetNetCode()==gnd and q.GetDrillSize().x]
    for c,R in con:
        s=list(touch('F',c,R)|touch('B',c,R))
        for a in s[1:]: par[root(a)]=root(s[0])
    add=0
    for iy in range(34,int(ISO[0]*10)-6):
        for ix in range(7,int(BW*10)-6):
            x,y=mm(ix*.1),mm(iy*.1); u=at('F',x,y); 
            if not u: continue
            v=at('B',x,y)
            if not v or root(u)==root(v): continue
            if at('F',x,y,mm(.26))!=u or at('B',x,y,mm(.26))!=v: continue
            if not(ANT[2]<ix*.1 or iy*.1>ANT[3]+.3): continue
            if any((h.x-x)**2+(h.y-y)**2<(d/2+mm(.15+.25))**2 for h,d in holes): continue
            if any(bb.GetLeft()-mm(.26)<x<bb.GetRight()+mm(.26) and bb.GetTop()-mm(.26)<y<bb.GetBottom()+mm(.26) for bb in smd): continue
            q=pcbnew.PCB_VIA(b); q.SetPosition(pcbnew.VECTOR2I(x,y)); q.SetDrill(mm(.3)); q.SetWidth(mm(.5)); q.SetNetCode(gnd); b.Add(q); holes.append((q.GetPosition(),mm(.3))); par[root(u)]=root(v); add+=1
    return add
h=heal(); fill(); h+=heal(); fill(); print('island joins',h)

# last step: ground pieces that are still separate get a thin track (and vias) to the main ground, found with a small maze search
from collections import deque
JOIN=[]     # both ends of every track made here
def pieces():
    P={0:Z['GND_F'].GetFilledPolysList(pcbnew.F_Cu),1:Z['GND_B'].GetFilledPolysList(pcbnew.B_Cu)}
    par={(l,i):(l,i) for l in P for i in range(P[l].OutlineCount())}
    def root(a):
        while par[a]!=a: a=par[a]
        return a
    boxes={k:P[k[0]].Outline(k[1]).BBox() for k in par}
    def at(l,x,y):
        v=pcbnew.VECTOR2I(int(x),int(y))
        for k,bb in boxes.items():
            if k[0]==l and bb.Contains(v) and P[l].Contains(v,k[1]): return k
    con=[(q.GetPosition(),q.GetWidth()/2-mm(.02)) for q in b.GetTracks() if q.GetClass()=='PCB_VIA' and q.GetNetCode()==gnd]
    for q in b.GetPads():       # plated holes: joined only where a spoke crosses the gap around the pad
        if q.GetNetCode()!=gnd or not q.GetDrillSize().x: continue
        ps=pcbnew.SHAPE_POLY_SET(); q.TransformShapeToPolygon(ps,pcbnew.F_Cu,mm(.1),5000); o=ps.Outline(0); pt=[]
        for j in range(o.PointCount()):
            u,v=o.CPoint(j),o.CPoint((j+1)%o.PointCount()); L=max(1,int(math.hypot(v.x-u.x,v.y-u.y)/5e4)); pt+=[(u.x+(v.x-u.x)*i/L,u.y+(v.y-u.y)*i/L) for i in range(L)]
        s=list({a for l in(0,1) for x,y in pt for a in [at(l,x,y)] if a})
        for a in s[1:]: par[root(a)]=root(s[0])
    for c,R in con:
        s=list({a for l in(0,1) for k in range(12) for a in [at(l,c.x+R*math.cos(k*math.pi/6),c.y+R*math.sin(k*math.pi/6))] if a})
        for a in s[1:]: par[root(a)]=root(s[0])
    for q in b.GetTracks():        # ground tracks that join two pieces
        if q.GetClass()=='PCB_TRACK' and q.GetNetCode()==gnd:
            l=0 if q.GetLayer()==pcbnew.F_Cu else 1; A,B=at(l,q.GetStart().x,q.GetStart().y),at(l,q.GetEnd().x,q.GetEnd().y)
            if A and B and root(A)!=root(B): par[root(A)]=root(B)
    for (l,x,y),(k,u,v) in JOIN:
        A,B=at(l,mm(x),mm(y)),at(k,mm(u),mm(v))
        if A and B and root(A)!=root(B): par[root(A)]=root(B)
    G={}
    for a in par: G.setdefault(root(a),[]).append(a)
    G=sorted(G.values(),key=lambda g:-sum(P[l].Outline(i).Area() for l,i in g)); return P,G
def bridge():
    P,G=pieces()
    if len(G)<2: return 0
    g=.1; W,H=int(BW/g)+1,int(ISO[0]/g)+1; tw=.15; vr=.25
    ok=[bytearray(b'\1'*(W*H)) for _ in(0,1)]; okv=bytearray(b'\1'*(W*H))
    for y in range(H):
        for x in range(W):
            X,Y=x*g,y*g
            if X<.4 or X>BW-.4 or Y>ISO[0]-.5 or Y<(7.35 if X<ANT[2]+.5 else 3.2): ok[0][y*W+x]=ok[1][y*W+x]=0
            if X<.65 or X>BW-.65 or Y>ISO[0]-.7 or Y<(7.55 if X<ANT[2]+.7 else 3.4): okv[y*W+x]=0
    cl=lambda n:.52 if n in HVN else .16 if n in PRE else .12
    def mark(x0,y0,x1,y1,dist,ls,n):
        r=tw/2+cl(n); rv=vr+cl(n); m=max(r,rv)
        for y in range(max(0,int((y0-m)/g)),min(H,int((y1+m)/g)+2)):
            for x in range(max(0,int((x0-m)/g)),min(W,int((x1+m)/g)+2)):
                d=dist(x*g,y*g); k=y*W+x
                if d<r:
                    for l in ls: ok[l][k]=0
                if d<rv: okv[k]=0
    for q in b.GetPads():
        bb=q.GetBoundingBox(); x0,y0,x1,y1=(v/1e6 for v in(bb.GetLeft(),bb.GetTop(),bb.GetRight(),bb.GetBottom())); th=q.GetAttribute()!=pcbnew.PAD_ATTRIB_SMD
        if y0>ISO[0]+1: continue
        D=lambda x,y:math.hypot(max(x0-x,0,x-x1),max(y0-y,0,y-y1))
        if q.GetNetCode()!=gnd:
            extra=max(0,q.GetParent().GetLocalClearance()/1e6-.11); mark(x0-extra,y0-extra,x1+extra,y1+extra,lambda x,y:max(0,D(x,y)-extra),(0,1) if th else (0,),q.GetNetname())
        else:                      # no via in solder pads
            for y in range(max(0,int((y0-.3)/g)),min(H,int((y1+.3)/g)+2)):
                for x in range(max(0,int((x0-.3)/g)),min(W,int((x1+.3)/g)+2)):
                    if D(x*g,y*g)<.28: okv[y*W+x]=0
    for q in b.GetTracks():
        if q.GetNetCode()==gnd: continue
        s,e,r=P2(q.GetStart()),P2(q.GetEnd()),q.GetWidth()/2e6
        def D(x,y,s=s,e=e,r=r):
            L=(e[0]-s[0])**2+(e[1]-s[1])**2; u=0 if L==0 else max(0,min(1,((x-s[0])*(e[0]-s[0])+(y-s[1])*(e[1]-s[1]))/L)); return max(0,math.hypot(x-s[0]-u*(e[0]-s[0]),y-s[1]-u*(e[1]-s[1]))-r)
        mark(min(s[0],e[0])-r,min(s[1],e[1])-r,max(s[0],e[0])+r,max(s[1],e[1])+r,D,(0,1) if q.GetClass()=='PCB_VIA' else (0,) if q.GetLayer()==pcbnew.F_Cu else (1,),q.GetNetname())
    for h,d in [(q.GetPosition(),q.GetDrillSize().x) for q in b.GetPads() if q.GetDrillSize().x]+[(q.GetPosition(),q.GetDrill()) for q in b.GetTracks() if q.GetClass()=='PCB_VIA']:
        R=d/2e6+.15+.26; hx,hy=h.x/1e6,h.y/1e6
        for y in range(max(0,int((hy-R)/g)),min(H,int((hy+R)/g)+2)):
            for x in range(max(0,int((hx-R)/g)),min(W,int((hx+R)/g)+2)):
                if math.hypot(x*g-hx,y*g-hy)<R: okv[y*W+x]=0
    for x0,y0,x1,y1 in(J3KEEP,):
        for y in range(int((y0-.3)/g),int((y1+.3)/g)+1):
            for x in range(int((x0-.3)/g),int((x1+.3)/g)+1): ok[0][y*W+x]=ok[1][y*W+x]=okv[y*W+x]=0
    def cells(grp):
        for l,i in grp:
            bb=P[l].Outline(i).BBox()
            for y in range(max(0,int(bb.GetTop()/1e5)),min(H,int(bb.GetBottom()/1e5)+2)):
                for x in range(max(0,int(bb.GetLeft()/1e5)),min(W,int(bb.GetRight()/1e5)+2)):
                    if ok[l][y*W+x] and P[l].Contains(pcbnew.VECTOR2I(x*100000,y*100000),i): yield l*W*H+y*W+x
    goal=set(cells(G[0])); made=0
    for grp in G[1:]:
        st=list(cells(grp)); prev={c:-1 for c in st}; Q=deque(st); hit=None
        while Q:
            c=Q.popleft()
            if c in goal: hit=c; break
            l,k=divmod(c,W*H); y,x=divmod(k,W)
            for dx,dy in((1,0),(-1,0),(0,1),(0,-1),(1,1),(-1,1),(1,-1),(-1,-1)):
                n=l*W*H+(y+dy)*W+x+dx
                if 0<=x+dx<W and 0<=y+dy<H and ok[l][(y+dy)*W+x+dx] and n not in prev: prev[n]=c; Q.append(n)
            n=(1-l)*W*H+k
            if okv[k] and ok[1-l][k] and n not in prev: prev[n]=c; Q.append(n)
        if hit is None: continue
        path=[]; c=hit
        while c!=-1: path.append(c); c=prev[c]
        q=[(c//(W*H),(c%(W*H))%W*g,(c%(W*H))//W*g) for c in path]; i=0
        while i<len(q)-1:
            if q[i][0]!=q[i+1][0]:
                v=pcbnew.PCB_VIA(b); v.SetPosition(pcbnew.VECTOR2I(mm(q[i][1]),mm(q[i][2]))); v.SetDrill(mm(.3)); v.SetWidth(mm(2*vr)); v.SetNetCode(gnd); b.Add(v); i+=1; continue
            j=i+1; d=(round(q[j][1]-q[i][1],2),round(q[j][2]-q[i][2],2))
            while j+1<len(q) and q[j+1][0]==q[i][0] and (round(q[j+1][1]-q[j][1],2),round(q[j+1][2]-q[j][2],2))==d: j+=1
            s=pcbnew.PCB_TRACK(b); s.SetStart(pcbnew.VECTOR2I(mm(q[i][1]),mm(q[i][2]))); s.SetEnd(pcbnew.VECTOR2I(mm(q[j][1]),mm(q[j][2]))); s.SetWidth(mm(tw)); s.SetLayer(pcbnew.B_Cu if q[i][0] else pcbnew.F_Cu); s.SetNetCode(gnd); b.Add(s); i=j
        JOIN.append((q[0],q[-1])); made+=1; break            # one at a time: the search map must be new for the next one
    return made
nb=0
for _ in range(12):
    if not bridge(): break
    nb+=1; fill()
print('ground pieces joined by a track',nb,'| still separate',len(pieces()[1])-1)
pcbnew.SaveBoard(fn,b)
t=list(b.GetTracks()); print('stitch vias',n,'| segments',sum(x.GetClass()=='PCB_TRACK' for x in t),'| vias',sum(x.GetClass()=='PCB_VIA' for x in t))
