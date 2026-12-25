"""Ground stitching vias and copper fill."""
import pcbnew,os,math
from design import *
K=os.environ.get('B7_OUT') or os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','kicad'); fn=f'{K}/{NAME}.kicad_pcb'; mm=pcbnew.FromMM
b=pcbnew.LoadBoard(fn); fill=lambda:pcbnew.ZONE_FILLER(b).Fill(b.Zones()); fill()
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
    for iy in range(int(3.4*5),int(ISO[0]*5)-3):
        for ix in range(4,int(BW*5)-3):
            x,y=mm(ix*.2),mm(iy*.2); u=at('F',x,y); 
            if not u: continue
            v=at('B',x,y)
            if not v or root(u)==root(v): continue
            if at('F',x,y,mm(.32))!=u or at('B',x,y,mm(.32))!=v: continue
            if any((h.x-x)**2+(h.y-y)**2<(d/2+mm(.15+.26))**2 for h,d in holes): continue
            if any(bb.GetLeft()-mm(.32)<x<bb.GetRight()+mm(.32) and bb.GetTop()-mm(.32)<y<bb.GetBottom()+mm(.32) for bb in smd): continue
            q=pcbnew.PCB_VIA(b); q.SetPosition(pcbnew.VECTOR2I(x,y)); q.SetDrill(mm(.3)); q.SetWidth(mm(.6)); q.SetNetCode(gnd); b.Add(q); holes.append((q.GetPosition(),mm(.3))); par[root(u)]=root(v); add+=1
    return add
h=heal(); fill(); print('island joins',h)
pcbnew.SaveBoard(fn,b)
t=list(b.GetTracks()); print('stitch vias',n,'| segments',sum(x.GetClass()=='PCB_TRACK' for x in t),'| vias',sum(x.GetClass()=='PCB_VIA' for x in t))
