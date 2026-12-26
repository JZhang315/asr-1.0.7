"""Place parts, assign nets, footprints made here, hand-drawn antenna line, vias to the inner layers. Writes the un-routed 4-layer board."""
import pcbnew,os,json,uuid,math
from design import *
T=os.path.dirname(os.path.abspath(__file__)); K=os.environ.get('B7_OUT') or os.path.join(T,'..','kicad'); L=K+'/b7-local.pretty'; os.makedirs(L,exist_ok=True)
F='/usr/share/kicad/footprints/'; mm=pcbnew.FromMM; V=lambda x,y:pcbnew.VECTOR2I(mm(x),mm(y))
uid=lambda s:str(uuid.uuid5(uuid.NAMESPACE_URL,'b7r2/'+s))
def fpfile(name,desc,pads,body,crt,tht=False,silk=None,dot=None,vias=()):
    """pads: (number,x,y,w,h[,paste list])"""
    s=f'(footprint "{name}" (version 20221018) (generator b7gen) (layer "F.Cu") (descr "{desc}") (attr {"through_hole" if tht else "smd"})\n'
    s+=f'(fp_text reference "REF**" (at 0 {-crt[1]-1}) (layer "F.SilkS") (effects (font (size 0.8 0.8) (thickness 0.12))))\n(fp_text value "{name}" (at 0 {crt[1]+1}) (layer "F.Fab") (effects (font (size 0.8 0.8) (thickness 0.12))))\n'
    for lay,(x,y),w in(('F.Fab',body,.1),('F.CrtYd',crt,.05)): s+=f'(fp_rect (start {-x} {-y}) (end {x} {y}) (stroke (width {w}) (type solid)) (fill none) (layer "{lay}"))\n'
    for a in silk or(): s+=f'(fp_line (start {a[0]} {a[1]}) (end {a[2]} {a[3]}) (stroke (width 0.12) (type solid)) (layer "F.SilkS"))\n'
    if dot: s+=f'(fp_circle (center {dot[0]} {dot[1]}) (end {dot[0]+.15} {dot[1]}) (stroke (width 0.12) (type solid)) (fill solid) (layer "F.SilkS"))\n'
    for n,x,y,w,h,*pa in pads:
        if tht: s+=f'(pad "{n}" thru_hole circle (at {x} {y}) (size {w} {h}) (drill 0.9) (layers "*.Cu" "*.Mask"))\n'
        elif pa:
            s+=f'(pad "{n}" smd rect (at {x} {y}) (size {w} {h}) (layers "F.Cu" "F.Mask"))\n'+''.join(f'(pad "" smd rect (at {a} {b}) (size {c} {d}) (layers "F.Paste"))\n' for a,b,c,d in pa[0])
        else: s+=f'(pad "{n}" smd rect (at {x} {y}) (size {w} {h}) (layers "F.Cu" "F.Paste" "F.Mask"))\n'
    for n,x,y in vias: s+=f'(pad "{n}" thru_hole circle (at {x} {y}) (size 0.5 0.5) (drill 0.3) (layers "*.Cu"))\n'
    open(f'{L}/{name}.kicad_mod','w').write(s+')\n')
fpfile('PTC_Radial_P5.08mm','Radial 250 V telecom PTC, 5.08 mm pitch',[(1,-2.54,0,1.7,1.7),(2,2.54,0,1.7,1.7)],(3.8,2.3),(4.05,2.55),tht=True,silk=[(-3.8,-2.4,3.8,-2.4),(-3.8,2.4,3.8,2.4)])
# TI RVM package, two rows. Land sizes from TI SWRA420 figure 16 (10 x 21 mil pads, 0.6 mm pitch); rows at 3.80 and 3.03 mm, body 8 x 8 mm (drawing 4211965)
def rvm():
    o=[]; W,H=.24,.53
    for r,(n,R) in enumerate(((10,3.80),(9,3.03))):
        c='AB'[r]; s=(n-1)*.3
        for i in range(n):
            t=round(-s+.6*i,3)
            o+=[(f'{c}{i+1}',t,R,W,H),(f'{c}{n+i+1}',R,round(-t,3),H,W),(f'{c}{2*n+i+1}',round(-t,3),-R,W,H),(f'{c}{3*n+i+1}',-R,t,H,W)]
    o.append(('D1',0,0,3.38,3.08,[(x,y,1.2,1.1) for x in(-.8,.8) for y in(-.72,.72)])); return o
fpfile('TI_RVM_VQFNP-MR-76_8x8mm','TI RVM (S-PVQFN-N76) 8x8 mm, two rows of pads, land pattern per TI SWRA420',rvm(),(4,4),(4.32,4.32),silk=[(-4.12,-3.3,-4.12,-4.12),(-4.12,-4.12,-3.3,-4.12),(3.3,-4.12,4.12,-4.12),(4.12,-4.12,4.12,-3.3),(4.12,3.3,4.12,4.12),(4.12,4.12,3.3,4.12)],dot=(-3.9,4.0),vias=[('D1',x,y) for x in(-1.25,0,1.25) for y in(-1.15,0,1.15)])
fpfile('Filter_Johanson_2450BP18C_3.2x1.6mm','Johanson 2450BP18C100C, land pattern per datasheet 1/20/2022',[(1,0,-1.025,1.75,1.0),(2,-1.825,0,1.0,.6),(3,0,1.025,1.75,1.0),(4,1.825,0,1.0,.6)],(1.6,.8),(2.5,1.7),dot=(-1.5,-1.2))
fpfile('C_2211_5728Metric','Safety capacitor 5.7 x 2.8 mm, 4.1 mm between the lands',[(1,-2.7,0,1.3,2.6),(2,2.7,0,1.3,2.6)],(2.85,1.4),(3.6,1.65),silk=[(-1.6,-1.52,1.6,-1.52),(-1.6,1.52,1.6,1.52)])
cls=lambda n,c,t,vd,vh:dict(name=n,clearance=c,track_width=t,via_diameter=vd,via_drill=vh,microvia_diameter=.3,microvia_drill=.1,diff_pair_gap=.25,diff_pair_width=.2,diff_pair_via_gap=.25,bus_width=12,wire_width=6,line_style=0,pcb_color='rgba(0, 0, 0, 0.000)',schematic_color='rgba(0, 0, 0, 0.000)')
PRO=json.dumps({'board':{'design_settings':{'rules':{'min_text_height':.6,'min_text_thickness':.08,'min_clearance':.11,'min_track_width':.13,'min_via_diameter':.45,'min_through_hole_diameter':.2,'min_hole_to_hole':.25,'min_copper_edge_clearance':.25,'min_hole_clearance':.2}}},'meta':{'filename':NAME+'.kicad_pro','version':1},
 'net_settings':{'classes':[cls('Default',.11,.13,.5,.3),cls('LINE',.5,.5,.8,.4),cls('PWR',.11,.13,.5,.3),cls('RF',.11,.36,.6,.3)],'meta':{'version':3},'netclass_patterns':[{'netclass':'LINE','pattern':'L_*'}]+[{'netclass':'PWR','pattern':n} for n in('+5V','+3V3','+1V8','VBAT','SYS','V5F')]+[{'netclass':'RF','pattern':'RF_*'}]},'schematic':{'legacy_lib_dir':'','legacy_lib_list':[]},'sheets':[[uid('root'),'']],'text_variables':{}},indent=1)
open(f'{K}/{NAME}.kicad_dru','w').write('''(version 1)
(rule "isolation line to USB side"
  (constraint clearance (min 4.0mm))
  (condition "A.NetClass == 'LINE' && B.NetClass != 'LINE' && B.NetName != ''"))
''')
fn=f'{K}/{NAME}.kicad_pcb'
b=pcbnew.CreateEmptyBoard(); b.SetCopperLayerCount(4); pcbnew.SaveBoard(fn,b); b=pcbnew.LoadBoard(fn)
b.SetCopperLayerCount(4); b.GetDesignSettings().SetBoardThickness(mm(1.6))
FC,BC,I1,I2=pcbnew.F_Cu,pcbnew.B_Cu,pcbnew.In1_Cu,pcbnew.In2_Cu
nets={}
def net(n):
    if n not in nets: nets[n]=pcbnew.NETINFO_ITEM(b,n); b.Add(nets[n])
    return nets[n]
for p in P:
    l,n=p['fp'].split(':'); fp=pcbnew.FootprintLoad(L if l=='local' else F+l+'.pretty',n); assert fp,p['fp']
    fp.SetFPID(pcbnew.LIB_ID('b7-local' if l=='local' else l,n)); fp.SetReference(p['ref']); fp.SetValue(p['val']); fp.SetPath(pcbnew.KIID_PATH('/'+uid(p['ref'])))
    b.Add(fp); fp.SetPosition(V(*p['pcb'])); fp.SetOrientationDegrees(p['prot'])
    for pad in fp.Pads():
        if pad.GetNumber() in p['nets']: pad.SetNet(net(p['nets'][pad.GetNumber()]))
        if (p['ref'],pad.GetNumber()) in(('Q1','2'),('J3','2'),('U1','D1'),('U2','49'),('FL1','1'),('FL1','3')): pad.SetZoneConnection(pcbnew.ZONE_CONNECTION_FULL)
    if p['ref']=='Q1': fp.SetLocalClearance(mm(.3))      # below 30 V here, behind the clamp D2
    fp.Reference().SetTextSize(V(.7,.7)); fp.Reference().SetTextThickness(mm(.11)); fp.Value().SetVisible(False)
def seg(x1,y1,x2,y2,lay,w):
    s=pcbnew.PCB_SHAPE(b); s.SetShape(pcbnew.SHAPE_T_SEGMENT); s.SetStart(V(x1,y1)); s.SetEnd(V(x2,y2)); s.SetLayer(lay); s.SetWidth(mm(w)); b.Add(s)
for a in((0,0,BW,0),(BW,0,BW,BH),(BW,BH,0,BH),(0,BH,0,0)): seg(*a,pcbnew.Edge_Cuts,.1)
def zone(poly,lays,netn=None,name='',prio=0,full=False):
    z=pcbnew.ZONE(b); ls=pcbnew.LSET()
    for l in lays: ls.AddLayer(l)
    z.SetLayerSet(ls); o=z.Outline(); o.NewOutline()
    for q in poly: o.Append(mm(q[0]),mm(q[1]))
    z.SetZoneName(name)
    if netn is None:
        z.SetIsRuleArea(True); z.SetDoNotAllowTracks(True); z.SetDoNotAllowVias(True); z.SetDoNotAllowCopperPour(True); z.SetDoNotAllowPads(False); z.SetDoNotAllowFootprints(False)
    else:
        z.SetNet(net(netn)); z.SetAssignedPriority(prio); z.SetLocalClearance(mm(.2)); z.SetMinThickness(mm(.2)); z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL if full else pcbnew.ZONE_CONNECTION_THERMAL); z.SetThermalReliefGap(mm(.2)); z.SetThermalReliefSpokeWidth(mm(.3)); z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
    b.Add(z)
R=lambda x1,y1,x2,y2:((x1,y1),(x2,y1),(x2,y2),(x1,y2))
zone(R(*ANT),[FC,I1,I2,BC],name='ANTENNA'); zone(R(0,ISO[0],BW,ISO[1]),[FC,I1,I2,BC],name='ISOLATION')
zone([(25.6,55.6),(31.5,55.6),(31.5,61.6),(25.6,61.6)],[FC],'L_LP','Q1_HEAT')
for l,n in((BC,'GND_B'),(FC,'GND_F'),(I1,'GND_1')): zone(GNDPOLY,[l],'GND',n)
zone(GNDPOLY,[I2],'+3V3','P3V3',0,True); zone(V18POLY,[I2],'+1V8','P1V8',1,True)
def text(t,x,y,s,a=0,front=False):
    q=pcbnew.PCB_TEXT(b); q.SetText(t); q.SetPosition(V(x,y)); q.SetLayer(pcbnew.F_SilkS if front else pcbnew.B_SilkS); q.SetMirrored(not front); q.SetTextSize(V(s,s)); q.SetTextThickness(mm(s*.15)); q.SetTextAngleDegrees(a); b.Add(q)
text('+',38.0,19.6,1.3,front=True); text('-',38.0,17.6,1.3,front=True); text('BATTERY 3.7V',37,14.3,1.0); text('+',37.6,19.6,1.3); text('-',37.6,17.6,1.3)
text('PHONE LINE\nHIGH VOLTAGE',24,51,1.6); text('B7 PHONE BRIDGE\nREV 2   7 x B7',20,33,1.4); text('ISOLATION - KEEP CLEAR',22,40,1.1)
lock=[]
def tk(n,w,*pt,lay=FC):
    for a,z in zip(pt,pt[1:]):
        t=pcbnew.PCB_TRACK(b); t.SetStart(V(*a)); t.SetEnd(V(*z)); t.SetWidth(mm(w)); t.SetLayer(lay); t.SetNet(net(n)); t.SetLocked(True); b.Add(t); lock.append(t)
def via(n,x,y,d=.5,h=.3):
    v=pcbnew.PCB_VIA(b); v.SetPosition(V(x,y)); v.SetDrill(mm(h)); v.SetWidth(mm(d)); v.SetNet(net(n)); v.SetLocked(True); b.Add(v); lock.append(v); return v
# antenna line: 50 ohm = 0.36 mm over the ground on inner layer 1 (0.21 mm below). Narrow only between two pads of U1
tk('RF_CHIP',.13,(12.6,18.17),(12.6,16.85)); tk('RF_CHIP',.36,(12.6,16.83),(12.6,16.42)); tk('RF_FIN',.36,(12.6,15.38),(12.6,14.28)); tk('RF_FOUT',.36,(12.6,10.62),(12.6,9.06)); tk('RF_FOUT',.36,(12.6,9.4),(11.71,9.4)); tk('RF_CON',.36,(10.69,9.4),(9.6,9.4),(9.3,9.7),(8.95,9.7))
tk('RF_ANT',.5,(12.6,8.04),(12.6,6.75))
for l in(FC,BC): tk('GND',.5,(14.7,6.75),(14.7,7.75),lay=l)      # antenna ground leg to the ground plane
# ground pins that lie next to a centre pad go straight to it (not B3: TI wants that one on its own via)
DIRECT={}
for r,ns in(('U1',('A24','A28')),('U2',('8','23','35','47'))):
    f=b.FindFootprintByReference(r); c=f.GetPosition().x/1e6,f.GetPosition().y/1e6
    for n in ns:
        q=f.FindPadByNumber(n).GetPosition(); x,y=q.x/1e6,q.y/1e6; DIRECT[(r,n)]=1; k=1.45 if r=='U1' else 2.7
        e=(x,c[1]+math.copysign(k,y-c[1])) if abs(y-c[1])>abs(x-c[0]) else (c[0]+math.copysign(k,x-c[0]),y); tk('GND',.13 if r=='U1' else .2,(x,y),e)
# ---- one via next to every pad of GND, 3.3 V and 1.8 V, placed before routing ----
P2=lambda v:(v.x/1e6,v.y/1e6)
pads=[q for q in b.GetPads()]; BB=[(q.GetBoundingBox().GetLeft()/1e6,q.GetBoundingBox().GetTop()/1e6,q.GetBoundingBox().GetRight()/1e6,q.GetBoundingBox().GetBottom()/1e6,q.GetNetname(),q.GetAttribute()!=pcbnew.PAD_ATTRIB_SMD) for q in pads]
rd=lambda r,x,y:math.hypot(max(r[0]-x,0,x-r[2]),max(r[1]-y,0,y-r[3]))
def segd(px,py,a,z):
    L=(z[0]-a[0])**2+(z[1]-a[1])**2; t=0 if L==0 else max(0,min(1,((px-a[0])*(z[0]-a[0])+(py-a[1])*(z[1]-a[1]))/L)); return math.hypot(px-a[0]-t*(z[0]-a[0]),py-a[1]-t*(z[1]-a[1]))
vias=[]; stubs=[]; miss=[]
fixed=[(P2(t.GetStart()),P2(t.GetEnd()),t.GetWidth()/2e6,t.GetNetname()) for t in lock]
def inside(poly,x,y,m):
    ok=False; n=len(poly)
    for i in range(n):
        (x1,y1),(x2,y2)=poly[i],poly[(i+1)%n]
        if (y1>y)!=(y2>y) and x<(x2-x1)*(y-y1)/(y2-y1)+x1: ok=not ok
    return ok and all(segd(x,y,poly[i],poly[(i+1)%n])>m for i in range(n))
order=sorted(range(len(pads)),key=lambda i:(pads[i].GetParent().GetReference() not in('U1','U2'),pads[i].GetNumber()[:1]!='B',i))
for i in order:
    q=pads[i]; n=q.GetNetname(); ref=q.GetParent().GetReference()
    if (ref,q.GetNumber()) in DIRECT or n not in PLANE or BB[i][5] or ref=='AE1' or q.GetNumber() in('D1','49') : continue
    c=q.GetPosition(); cx,cy=P2(c); best=None; d,h=.5,.3; r=d/2; ws=(.2,.15,.13) if ref in('U1','U2','U3') else (.3,.2)
    for w,R_ in [(a,z) for a in ws for z in [k*.05 for k in range(8,56)]]:
        for k in range(24):
            x=cx+R_*math.cos(k*math.pi/12); y=cy+R_*math.sin(k*math.pi/12)
            if not inside(GNDPOLY,x,y,.28): continue
            if n=='+1V8' and not inside(V18POLY,x,y,.4): continue
            if n=='+3V3' and (inside(V18POLY,x,y,0) or any(segd(x,y,V18POLY[j],V18POLY[(j+1)%len(V18POLY)])<.5 for j in range(len(V18POLY)))): continue
            if J3KEEP[0]-.3<x<J3KEEP[2]+.3 and J3KEEP[1]-.3<y<J3KEEP[3]+.3: continue
            if any(rd(o,x,y)<r+(.125 if o[4]!=n else .03) for o in BB): continue
            if any(math.hypot(x-v[0],y-v[1])<(.56 if v[2]==n else .64) for v in vias): continue
            if any(segd(x,y,u[0],u[1])<u[2]+r+(.125 if u[3]!=n else -.05) for u in stubs+fixed): continue
            if any(rd(o,cx+(x-cx)*t/10,cy+(y-cy)*t/10)<w/2+.12 for t in range(11) for o in BB if o[4]!=n): continue
            if any(u[3]!=n and segd(cx+(x-cx)*t/10,cy+(y-cy)*t/10,u[0],u[1])<w/2+u[2]+.12 for t in range(11) for u in stubs+fixed): continue
            if any(v[2]!=n and segd(v[0],v[1],(cx,cy),(x,y))<.25+w/2+.12 for v in vias): continue
            best=(x,y); break
        if best: break
    if not best: miss.append((ref,q.GetNumber(),n)); continue
    vias.append((*best,n)); via(n,*best,d,h); stubs.append(((cx,cy),best,w/2,n)); tk(n,w,(cx,cy),best)
print('vias to the inner layers',len(vias),'no room for',miss)
pcbnew.SaveBoard(fn,b); open(f'{K}/{NAME}.kicad_pro','w').write(PRO)
print('parts',len(b.GetFootprints()),'nets',b.GetNetCount())
