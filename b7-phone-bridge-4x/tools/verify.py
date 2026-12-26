"""Independent checks: board nets == schematic netlist, and copper distance across the isolation barrier."""
import pcbnew,re,math,sys,os
from design import *
K=os.environ.get('B7_OUT') or os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','kicad'); b=pcbnew.LoadBoard(f'{K}/{NAME}.kicad_pcb')
t=open(K+'/netlist.net').read(); sch={}
for blk in re.split(r'\(net \(code',t)[1:]:
    n=re.search(r'\(name "([^"]*)"',blk)[1]
    for r,p in re.findall(r'\(node \(ref "([^"]*)"\) \(pin "([^"]*)"',blk): sch[(r,p)]='' if n.startswith('unconnected') else n
pcb={}
for p in b.GetPads():
    if p.GetNumber(): pcb[(p.GetParent().GetReference(),p.GetNumber())]=p.GetNetname()
diff=[(k,sch.get(k,''),pcb.get(k,'')) for k in set(sch)|set(pcb) if sch.get(k,'')!=pcb.get(k,'')]
print('schematic vs board: pads',len(pcb),'differences',len(diff),diff[:6])
A=[];B=[]
def pts(ps):
    for i in range(ps.OutlineCount()):
        o=ps.Outline(i); m=o.PointCount()
        for j in range(m):
            a,z=o.CPoint(j),o.CPoint((j+1)%m); L=max(1,int(math.hypot(z.x-a.x,z.y-a.y)/2e5))
            for q in range(L): yield((a.x+(z.x-a.x)*q/L)/1e6,(a.y+(z.y-a.y)*q/L)/1e6)
def add(n,ps,what):
    if n: (A if n.startswith('L_') else B).extend((x,y,what) for x,y in pts(ps))
for p in b.GetPads(): ps=pcbnew.SHAPE_POLY_SET(); p.TransformShapeToPolygon(ps,pcbnew.F_Cu,0,5000); add(p.GetNetname(),ps,p.GetParent().GetReference()+'.'+p.GetNumber())
for q in b.GetTracks():
    a,z,r=q.GetStart(),q.GetEnd(),q.GetWidth()/2e6; L=max(1,int(math.hypot(z.x-a.x,z.y-a.y)/2e5)); n=q.GetNetname()
    for k in range(L+1):
        for m in range(24): (A if n.startswith('L_') else B).append(((a.x+(z.x-a.x)*k/L)/1e6+r*math.cos(m*math.pi/12),(a.y+(z.y-a.y)*k/L)/1e6+r*math.sin(m*math.pi/12),'track '+n))
for z in b.Zones():
    if not z.GetIsRuleArea(): add(z.GetNetname(),z.GetFilledPolysList(z.GetLayer()),z.GetNetname()+' pour')
A=[a for a in A if a[1]<ISO[1]+10]; B=[a for a in B if a[1]>ISO[0]-8]
from scipy.spatial import cKDTree
dd,ii=cKDTree([y[:2] for y in B]).query([x[:2] for x in A]); m=int(dd.argmin()); d,a,c=float(dd[m]),A[m][2],B[int(ii[m])][2]
print(f'isolation: smallest line-to-USB-side copper distance {d:.2f} mm between {a} and {c}'); ok=not diff and d>=4.0
print('VERIFY','PASS' if ok else 'FAIL'); sys.exit(not ok)
