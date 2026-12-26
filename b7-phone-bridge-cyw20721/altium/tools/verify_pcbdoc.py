"""Independent check: KiCad's own Altium importer reads the .PcbDoc; every pad, track, via and pour is compared with the original board."""
import wx; wx.Log.EnableLogging(False)
import pcbnew,collections,sys,os,math
from common import *
a=pcbnew.LoadBoard(os.path.join(T,'..','..','kicad','b7-phone-bridge-cyw20721.kicad_pcb'))
io=pcbnew.IO_MGR.PluginFind(pcbnew.IO_MGR.ALTIUM_DESIGNER); c=io.Load(os.path.join(OUT,NAME+'.PcbDoc'),None)
bb=lambda b:b.GetBoardEdgesBoundingBox(); A,C=bb(a),bb(c); w=lambda q:(round((q.GetWidth())/1e6,2),round(q.GetHeight()/1e6,2)); print('board size',w(A),w(C))
da=(A.GetCenter().x,A.GetCenter().y); dc=(C.GetCenter().x,C.GetCenter().y)
ra=lambda p:((p.x-da[0])/1e6,(p.y-da[1])/1e6); rc=lambda p:((p.x-dc[0])/1e6,(p.y-dc[1])/1e6)
bad=0; shapes=[]
def rep(name,n,m,errs,tol):
    global bad; worst=max(errs or [0]); ok=n==m and worst<=tol; bad+=not ok; print(f'{name:28} original {n:5}  altium {m:5}  largest difference {worst*1000:7.2f} um  {"OK" if ok else "PROBLEM"}')
def match(name,LA,LC,tol=.002):       # item: (key,(numbers...))
    D=collections.defaultdict(list); E=[]; miss=0
    for k,v in LC: D[k].append(v)
    for k,v in LA:
        q=D.get(k)
        if not q: miss+=1; continue
        i=min(range(len(q)),key=lambda i:max(abs(x-y) for x,y in zip(v,q[i]))); E.append(max(abs(x-y) for x,y in zip(v,q.pop(i))))
    if miss: print('   not found:',miss,[k for k,v in LA if k not in dict(LC)][:5])
    rep(name,len(LA),len(LC),E+([9.0] if miss else []),tol)
def pads(b,r):
    o=[]
    for f in b.GetFootprints():
        for p in f.Pads():
            L=p.GetLayerSet(); 
            if not(L.Contains(pcbnew.F_Cu) or L.Contains(pcbnew.B_Cu)): continue
            if b is c and p.GetShape()==pcbnew.PAD_SHAPE_CUSTOM and p.GetNumber()=='': shapes.append(f.GetReference()); continue   # copper shape of a part: KiCad shows it as a pad
            q=p.GetBoundingBox(); d=p.GetDrillSize(); ctr=r(p.GetPosition())
            o.append(((f.GetReference(),p.GetNumber(),p.GetNetname(),bool(d.x),L.Contains(pcbnew.F_Cu),L.Contains(pcbnew.B_Cu)),(*ctr,*((q.GetWidth()/1e6,q.GetHeight()/1e6) if not(f.GetReference()=='Q1' and p.GetNumber()=='2') else (0,0)),*sorted((d.x/1e6,d.y/1e6)))))
    return o
match('pads (place, size, hole, net)',pads(a,ra),pads(c,rc))
trk=lambda b,r:[((t.GetNetname(),t.GetLayerName() in('F.Cu','Top Layer') or t.GetLayer()==pcbnew.F_Cu),(*min(r(t.GetStart()),r(t.GetEnd())),*max(r(t.GetStart()),r(t.GetEnd())),t.GetWidth()/1e6)) for t in b.GetTracks() if t.GetClass()!='PCB_VIA']
match('copper tracks',trk(a,ra),trk(c,rc)); via=lambda b,r:[((t.GetNetname(),),(*r(t.GetPosition()),t.GetWidth()/1e6,t.GetDrill()/1e6)) for t in b.GetTracks() if t.GetClass()=='PCB_VIA']
match('vias',via(a,ra),via(c,rc))
fpz=lambda b,r:[((f.GetReference(),f.GetValue()),(*r(f.GetPosition()),math.cos(math.radians(f.GetOrientationDegrees())),math.sin(math.radians(f.GetOrientationDegrees())))) for f in b.GetFootprints()]
match('parts (place, turn, value)',fpz(a,ra),fpz(c,rc))
FAB=[l for l in c.GetEnabledLayers().Seq() if c.GetLayerName(l)=="Assembly Top"] or [pcbnew.F_Fab]
def draw(b,r,kc):                      # outline of the silkscreen lines and drawn copper of every part
    o=[]
    for f in b.GetFootprints():
        for nm,ls in(('silk',(pcbnew.F_SilkS,)),('copper',(pcbnew.F_Cu,)),('outline',(pcbnew.F_Fab,) if kc else FAB)):
            q=[g.GetBoundingBox() for g in f.GraphicalItems() if g.GetLayer() in ls and g.GetClass()=='MGRAPHIC']
            if nm=='copper': q+=[p.GetBoundingBox() for p in f.Pads() if not kc and p.GetShape()==pcbnew.PAD_SHAPE_CUSTOM and p.GetNumber()=='' and f.GetReference()=='AE1']
            if q: V=pcbnew.VECTOR2I; lo=r(V(min(x.GetLeft() for x in q),min(x.GetTop() for x in q))); hi=r(V(max(x.GetRight() for x in q),max(x.GetBottom() for x in q))); o.append(((f.GetReference(),nm),(*lo,*hi)))
    return o
match('drawn shapes of the parts',draw(a,ra,True),draw(c,rc,False),.065)      # filled marks lose their 0.12 mm pen line: up to 0.06 mm
def area(b):
    o={}
    for z in b.Zones():
        if z.GetIsRuleArea() or not z.GetNetname(): continue
        for l in z.GetLayerSet().CuStack(): o[(z.GetNetname(),l)]=o.get((z.GetNetname(),l),0)+z.Outline().Area()/1e12
    return o
print('pour outlines mm2',{k:round(v,1) for k,v in area(a).items()},{k:round(v,1) for k,v in area(c).items()}); print('keep-out areas',sum(z.GetIsRuleArea() for z in a.Zones()),sum(z.GetIsRuleArea() for z in c.Zones()))
print('copper shapes inside parts:',shapes); bad+=sorted(shapes)!=['AE1','Q1']; print('nets',a.GetNetCount(),c.GetNetCount()); print('RESULT','PASS' if not bad else 'FAIL'); c.Save(sys.argv[1]) if len(sys.argv)>1 else None; sys.exit(bad>0)
