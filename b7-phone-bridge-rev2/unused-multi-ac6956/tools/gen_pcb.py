"""Place parts, assign nets, footprints made here, hand-drawn antenna line, vias to the inner layers. Writes the un-routed 2-layer board."""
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
fpfile('C_2211_5728Metric','Safety capacitor 5.7 x 2.8 mm, 4.1 mm between the lands',[(1,-2.7,0,1.3,2.6),(2,2.7,0,1.3,2.6)],(2.85,1.4),(3.6,1.65),silk=[(-1.6,-1.52,1.6,-1.52),(-1.6,1.52,1.6,1.52)])
cls=lambda n,c,t,vd,vh:dict(name=n,clearance=c,track_width=t,via_diameter=vd,via_drill=vh,microvia_diameter=.3,microvia_drill=.1,diff_pair_gap=.25,diff_pair_width=.2,diff_pair_via_gap=.25,bus_width=12,wire_width=6,line_style=0,pcb_color='rgba(0, 0, 0, 0.000)',schematic_color='rgba(0, 0, 0, 0.000)')
PRO=json.dumps({'board':{'design_settings':{'rules':{'min_text_height':.6,'min_text_thickness':.08,'min_clearance':.11,'min_track_width':.13,'min_via_diameter':.45,'min_through_hole_diameter':.2,'min_hole_to_hole':.25,'min_copper_edge_clearance':.25,'min_hole_clearance':.2}}},'meta':{'filename':NAME+'.kicad_pro','version':1},
 'net_settings':{'classes':[cls('Default',.11,.13,.5,.3),cls('LINE',.5,.5,.8,.4),cls('PWR',.11,.13,.5,.3),cls('RF',.15,.5,.6,.3)],'meta':{'version':3},'netclass_patterns':[{'netclass':'LINE','pattern':'L_*'}]+[{'netclass':'PWR','pattern':n} for n in('+5V','+3V3','VBAT','LDO_IN','BAT_N')]+[{'netclass':'RF','pattern':'RF_*'}]},'schematic':{'legacy_lib_dir':'','legacy_lib_list':[]},'sheets':[[uid('root'),'']],'text_variables':{}},indent=1)
open(f'{K}/{NAME}.kicad_dru','w').write('''(version 1)
(rule "isolation line to USB side"
  (constraint clearance (min 4.0mm))
  (condition "A.NetClass == 'LINE' && B.NetClass != 'LINE' && B.NetName != ''"))
''')
fn=f'{K}/{NAME}.kicad_pcb'
b=pcbnew.CreateEmptyBoard(); pcbnew.SaveBoard(fn,b); b=pcbnew.LoadBoard(fn)
FC,BC=pcbnew.F_Cu,pcbnew.B_Cu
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
        if (p['ref'],pad.GetNumber())==('Q1','2') or (p['ref'][:2]=='J3' and pad.GetNumber()=='2') or (p['ref'] in CHIPS and pad.GetNumber()=='33'): pad.SetZoneConnection(pcbnew.ZONE_CONNECTION_FULL)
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
for i,q in enumerate(ANTS): zone(R(*q),[FC,BC],name='ANTENNA'+'ABCD'[i])
zone(R(0,ISO[0],BW,ISO[1]),[FC,BC],name='ISOLATION')
zone([(25.6,75.6),(31.5,75.6),(31.5,81.6),(25.6,81.6)],[FC],'L_LP','Q1_HEAT')
def gndpoly():                                # USB side without the strips at the antennas
    ps=pcbnew.SHAPE_POLY_SET(); ps.NewOutline(); [ps.Append(mm(x),mm(y)) for x,y in R(.3,.3,BW-.3,ISO[0]-.4)]
    for q in NOGND:
        c=pcbnew.SHAPE_POLY_SET(); c.NewOutline(); [c.Append(mm(x),mm(y)) for x,y in R(q[0]-(.5 if q[0]<1 else 0),q[1]-(.5 if q[1]<1 else 0),q[2]+(.5 if q[2]>BW-1 else 0),q[3])]; ps.BooleanSubtract(c,pcbnew.SHAPE_POLY_SET.PM_FAST)
    assert ps.OutlineCount()==1; o=ps.Outline(0); return [(o.CPoint(i).x/1e6,o.CPoint(i).y/1e6) for i in range(o.PointCount())]
GNDPOLY=gndpoly()
for l,n in((BC,'GND_B'),(FC,'GND_F')): zone(GNDPOLY,[l],'GND',n)
def text(t,x,y,s,a=0,front=False):
    q=pcbnew.PCB_TEXT(b); q.SetText(t); q.SetPosition(V(x,y)); q.SetLayer(pcbnew.F_SilkS if front else pcbnew.B_SilkS); q.SetMirrored(not front); q.SetTextSize(V(s,s)); q.SetTextThickness(mm(s*.15)); q.SetTextAngleDegrees(a); b.Add(q)
text('+',2.3,19.15,1.3,front=True); text('-',4.3,19.15,1.3,front=True); text('+',2.3,17.7,1.3); text('-',4.3,17.7,1.3); text('BATTERY 3.7V',6.6,19.6,1.0)
text('PHONE LINE\nHIGH VOLTAGE',22,72,1.6); text('B7 PHONE BRIDGE\nREV 2   4 OR 7 WATCHES',23,46,1.3); text('ISOLATION - KEEP CLEAR',23,60,1.1)
lock=[]
def tk(n,w,*pt,lay=FC):
    for a,z in zip(pt,pt[1:]):
        t=pcbnew.PCB_TRACK(b); t.SetStart(V(*a)); t.SetEnd(V(*z)); t.SetWidth(mm(w)); t.SetLayer(lay); t.SetNet(net(n)); t.SetLocked(True); b.Add(t); lock.append(t)
def via(n,x,y,d=.5,h=.3):
    v=pcbnew.PCB_VIA(b); v.SetPosition(V(x,y)); v.SetDrill(mm(h)); v.SetWidth(mm(d)); v.SetNet(net(n)); v.SetLocked(True); b.Add(v); lock.append(v); return v
# antenna line of every radio site: the lines of Rev H, turned with the site
for c,(s_,f_,_o) in SITES.items():
    def st(n,w,*pt,lay=FC): tk(n if n=='GND' else n+'_'+c,w,*[f_(x,y,0)[0] for x,y in pt],lay=lay)
    st('RF_CHIP',.2,(12.65,13.2),(12.65,12.3)); st('RF_CHIP',.5,(12.65,12.2),(12.65,10.88)); st('RF_CHIP',.4,(12.65,11.83),(13.27,11.83)); st('RF_CHIP',.4,(12.65,11.85),(12.16,11.85))
    st('RF_ANT',.5,(12.65,9.92),(12.65,8.95)); st('RF_ANT',.4,(12.65,8.95),(13.27,8.95)); st('RF_ANT',1.0,(12.65,8.6),(12.65,7.4)); st('RF_ANT',.5,(12.65,7.4),(12.65,6.75)); st('RF_CON',.5,(11.14,11.85),(11.14,11.69),(9.75,10.3))
    st('GND',.15,(15.45,17.1),(15.4,16.9),(15.4,16.5),(15.3,16.35))      # audio ground pin to the pad under the chip
    tk('VBAT',.2,*[f_(x,y,0)[0] for x,y in((15.05,13.2),(15.05,12.85),(15.25,12.65),(16.0,12.65),(16.35,12.3),(16.35,12.01))]); tk('VBAT',.5,*[f_(x,y,0)[0] for x,y in((16.35,12.01),(17.1,11.6),(17.5,11.05),(17.35,9.8))]); via('VBAT',*f_(17.5,11.05,0)[0],.8,.4)
    st('BTAVDD',.2,(14.65,13.2),(14.65,12.7),(15.1,12.2),(15.3,12.01))
    for l in(FC,BC): st('GND',.5,(14.75,6.75),(14.75,7.75),lay=l)        # antenna ground leg to the ground plane
# ---- one via next to every ground pad, placed before routing ----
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
order=sorted(range(len(pads)),key=lambda i:(pads[i].GetParent().GetReference() not in CHIPS,i))
for i in order:
    q=pads[i]; n=q.GetNetname(); ref=q.GetParent().GetReference()
    if n not in PLANE or BB[i][5] or ref.startswith('AE1') or ref in CHIPS: continue
    c=q.GetPosition(); cx,cy=P2(c); best=None; d,h=.5,.3; r=d/2; ws=(.2,.15,.13) if ref in('U5','U9','U24') else (.3,.2)
    for w,R_ in [(a,z) for a in ws for z in [k*.05 for k in range(8,56)]]:
        for k in range(24):
            x=cx+R_*math.cos(k*math.pi/12); y=cy+R_*math.sin(k*math.pi/12)
            if not inside(GNDPOLY,x,y,.28): continue
            if any(q_[0]-.3<x<q_[2]+.3 and q_[1]-.3<y<q_[3]+.3 for q_ in J3KEEPS): continue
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
print('ground vias',len(vias),'no room for',miss)
pcbnew.SaveBoard(fn,b); open(f'{K}/{NAME}.kicad_pro','w').write(PRO)
print('parts',len(b.GetFootprints()),'nets',b.GetNetCount())
