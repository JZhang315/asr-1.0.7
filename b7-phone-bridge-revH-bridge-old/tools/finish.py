"""Ground stitching vias and copper fill."""
import pcbnew,os,math
from design import *
K=os.environ.get('B7_OUT') or os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','kicad'); fn=f'{K}/{NAME}.kicad_pcb'; mm=pcbnew.FromMM
b=pcbnew.LoadBoard(fn); fill=lambda:pcbnew.ZONE_FILLER(b).Fill(b.Zones())
# widen the supply and converter tracks wherever the neighbours allow it
FAT={'+3V3':.4,'+5V':.5,'VBAT':.5,'BAT_N':.5,'LDO_IN':.4,'VA':.3,'BTAVDD':.3,'VMID':.25,'LEDA':.25,'LEDK':.25,'VB':.2}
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
            free=min(free,segd(a,z,u[0],u[1])-u[2]-(.17 if u[3] in PRE else .125))
    for r in pb:
        if r[4]!=n and (r[5] or l==pcbnew.F_Cu): free=min(free,rd(a,z,r)-max(.17 if r[4] in PRE else .125,r[6]+.01))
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
    con=[(q.GetPosition(),q.GetWidth()/2+mm(.05)) for q in b.GetTracks() if q.GetClass()=='PCB_VIA' and q.GetNetCode()==gnd]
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
pcbnew.SaveBoard(fn,b)
t=list(b.GetTracks()); print('stitch vias',n,'| segments',sum(x.GetClass()=='PCB_TRACK' for x in t),'| vias',sum(x.GetClass()=='PCB_VIA' for x in t))
