"""Ground stitching vias and copper fill."""
import pcbnew,os
from design import *
K=os.environ.get('B7_OUT') or os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','kicad'); fn=f'{K}/{NAME}.kicad_pcb'; mm=pcbnew.FromMM
b=pcbnew.LoadBoard(fn); fill=lambda:pcbnew.ZONE_FILLER(b).Fill(b.Zones()); fill()
gnd=b.FindNet('GND').GetNetCode(); Z={z.GetZoneName():z for z in b.Zones()}; n=0
holes=[(q.GetPosition(),q.GetDrillSize().x) for q in b.GetPads() if q.GetDrillSize().x]+[(q.GetPosition(),q.GetDrill()) for q in b.GetTracks() if q.GetClass()=='PCB_VIA']
smd=[q.GetBoundingBox() for q in b.GetPads() if q.GetAttribute()==pcbnew.PAD_ATTRIB_SMD]
for iy in range(5,int(ISO[0]*2)-1):
    for ix in range(2,int(BW*2)-1):
        x,y=ix*.5,iy*.5; p=pcbnew.VECTOR2I(mm(x),mm(y))
        if any((h.x-p.x)**2+(h.y-p.y)**2<mm(1.9)**2 for h,_ in holes): continue
        if not all(Z[z].HitTestFilledArea(l,pcbnew.VECTOR2I(p.x+mm(dx),p.y+mm(dy)),0) for z,l in(('GND_F',pcbnew.F_Cu),('GND_B',pcbnew.B_Cu)) for dx in(-.33,0,.33) for dy in(-.33,0,.33)): continue
        if any(bb.GetLeft()-mm(.35)<p.x<bb.GetRight()+mm(.35) and bb.GetTop()-mm(.35)<p.y<bb.GetBottom()+mm(.35) for bb in smd): continue
        v=pcbnew.PCB_VIA(b); v.SetPosition(p); v.SetDrill(mm(.3)); v.SetWidth(mm(.6)); v.SetNetCode(gnd); b.Add(v); holes.append((p,mm(.3))); n+=1
fill(); pcbnew.SaveBoard(fn,b)
t=list(b.GetTracks()); print('stitch vias',n,'| segments',sum(x.GetClass()=='PCB_TRACK' for x in t),'| vias',sum(x.GetClass()=='PCB_VIA' for x in t))
