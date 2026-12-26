"""Place parts, assign nets, write the un-routed board + DSN."""
import pcbnew,os,json,uuid,shutil,sys
from design import *
T=os.path.dirname(os.path.abspath(__file__)); K=os.environ.get('B7_OUT') or os.path.join(T,'..','kicad'); L=K+'/b7-local.pretty'; os.makedirs(L,exist_ok=True)
F='/usr/share/kicad/footprints/'; mm=pcbnew.FromMM; V=lambda x,y:pcbnew.VECTOR2I(mm(x),mm(y))
uid=lambda s:str(uuid.uuid5(uuid.NAMESPACE_URL,'b7/'+s))
def simple(name,pads,body,desc,tht=False):
    x,y=body; s=f'(footprint "{name}" (version 20221018) (generator b7gen) (layer "F.Cu") (descr "{desc}") (attr {"through_hole" if tht else "smd"})\n(fp_text reference "REF**" (at 0 {-y-1}) (layer "F.SilkS") (effects (font (size 0.8 0.8) (thickness 0.12))))\n(fp_text value "{name}" (at 0 {y+1}) (layer "F.Fab") (effects (font (size 0.8 0.8) (thickness 0.12))))\n'
    for lay,m,w in(('F.Fab',0,.1),('F.CrtYd',.25,.05)):
        X=max(x,max(abs(p[1])+p[3]/2 for p in pads)) if lay=='F.CrtYd' else x
        s+=f'(fp_rect (start {-X-m} {-y-m}) (end {X+m} {(y if lay=='F.Fab' else max(y,max(q[2]+q[4]/2 for q in pads)))+m}) (stroke (width {w}) (type solid)) (fill none) (layer "{lay}"))\n'
    for yy in(-y-.1,y+.1): s+=f'(fp_line (start {-x} {yy}) (end {x} {yy}) (stroke (width 0.12) (type solid)) (layer "F.SilkS"))\n'
    if not tht: s+=f'(fp_circle (center {-x-.6} {-y+.2}) (end {-x-.4} {-y+.2}) (stroke (width 0.15) (type solid)) (fill solid) (layer "F.SilkS"))\n'
    for n,px,py,w,h in pads:
        s+=f'(pad "{n}" '+(f'thru_hole circle (at {px} {py}) (size {w} {h}) (drill 0.9) (layers "*.Cu" "*.Mask"))\n' if tht else f'smd rect (at {px} {py}) (size {w} {h}) (layers "F.Cu" "F.Paste" "F.Mask"))\n')
    open(f'{L}/{name}.kicad_mod','w').write(s+')\n')
simple('Cap_Safety_2211',[(1,-3.05,0,1.6,2.8),(2,3.05,0,1.6,2.8)],(2.85,1.4),'Safety capacitor 5.7 x 2.8 mm, Murata GA352, 4.5 mm between the pads (maker)')
simple('PTC_Radial_P5.08mm',[(1,-2.54,0,1.7,1.7),(2,2.54,0,1.7,1.7)],(3.8,2.3),'Radial 250 V telecom PTC, 5.08 mm pitch',True)
cls=lambda n,c,t,vd,vh:dict(name=n,clearance=c,track_width=t,via_diameter=vd,via_drill=vh,microvia_diameter=.3,microvia_drill=.1,diff_pair_gap=.25,diff_pair_width=.2,diff_pair_via_gap=.25,bus_width=12,wire_width=6,line_style=0,pcb_color='rgba(0, 0, 0, 0.000)',schematic_color='rgba(0, 0, 0, 0.000)')
PRO=json.dumps({'board':{'design_settings':{'rules':{'min_text_height':.6,'min_text_thickness':.08,'min_clearance':.11,'min_track_width':.13,'min_via_diameter':.45,'min_through_hole_diameter':.2,'min_hole_to_hole':.25,'min_copper_edge_clearance':.25,'min_hole_clearance':.2}}},'meta':{'filename':NAME+'.kicad_pro','version':1},
 'net_settings':{'classes':[cls('Default',.11,.13,.5,.3),cls('LINE',.5,.5,.8,.4),cls('PWR',.11,.13,.5,.3),cls('RF',.15,.6,.6,.3),cls('PULSE',.5,.3,.6,.3)],'meta':{'version':3},'netclass_patterns':[{'netclass':'LINE','pattern':'L_*'},{'netclass':'PWR','pattern':'+5V'},{'netclass':'PWR','pattern':'+3V3'},{'netclass':'PWR','pattern':'VBAT'},{'netclass':'PWR','pattern':'SYS'},{'netclass':'RF','pattern':'RF_*'},{'netclass':'PULSE','pattern':'CT?'}]},'schematic':{'legacy_lib_dir':'','legacy_lib_list':[]},'sheets':[[uid('root'),'']],'text_variables':{}},indent=1)
open(f'{K}/{NAME}.kicad_dru','w').write(f'''(version 1)
(rule "isolation line to USB side"
  (constraint clearance (min 4.0mm))
  (condition "A.NetClass == 'LINE' && B.NetClass != 'LINE' && B.NetName != ''"))
''')
fn=f'{K}/{NAME}.kicad_pcb'
b=pcbnew.CreateEmptyBoard(); pcbnew.SaveBoard(fn,b); 
b=pcbnew.LoadBoard(fn)
nets={}
def net(n):
    if n not in nets: nets[n]=pcbnew.NETINFO_ITEM(b,n); b.Add(nets[n])
    return nets[n]
for p in P:
    l,n=p['fp'].split(':'); fp=pcbnew.FootprintLoad(L if l=='local' else F+l+'.pretty',n)
    fp.SetFPID(pcbnew.LIB_ID('b7-local' if l=='local' else l,n)); fp.SetReference(p['ref']); fp.SetValue(p['val']); fp.SetPath(pcbnew.KIID_PATH('/'+uid(p['ref'])))
    b.Add(fp); fp.SetPosition(V(*p['pcb'])); fp.SetOrientationDegrees(p['prot'])
    for pad in fp.Pads():
        if pad.GetNumber() in p['nets']: pad.SetNet(net(p['nets'][pad.GetNumber()]))
    if p['ref']=='Q1': fp.SetLocalClearance(mm(.3))      # below 30 V here, behind the clamp D2
    if p['ref'] in('U1','U2'):
        for pad in fp.Pads():
            if pad.GetNumber() in('41','21') and pad.GetNetname()=='GND': pad.SetZoneConnection(pcbnew.ZONE_CONNECTION_FULL)
    for pad in fp.Pads():
        if (p['ref'],pad.GetNumber()) in(('Q1','2'),('J3','2')): pad.SetZoneConnection(pcbnew.ZONE_CONNECTION_FULL)
    fp.Reference().SetTextSize(V(.7,.7)); fp.Reference().SetTextThickness(mm(.11)); fp.Value().SetVisible(False)
def seg(x1,y1,x2,y2,lay,w):
    s=pcbnew.PCB_SHAPE(b); s.SetShape(pcbnew.SHAPE_T_SEGMENT); s.SetStart(V(x1,y1)); s.SetEnd(V(x2,y2)); s.SetLayer(lay); s.SetWidth(mm(w)); b.Add(s)
for a in((0,0,BW,0),(BW,0,BW,BH),(BW,BH,0,BH),(0,BH,0,0)): seg(*a,pcbnew.Edge_Cuts,.1)
def zone(x1,y1,x2,y2,lays,netn=None,keep=False,name='',poly=None):
    z=pcbnew.ZONE(b); ls=pcbnew.LSET()
    for l in lays: ls.AddLayer(l)
    z.SetLayerSet(ls); o=z.Outline(); o.NewOutline()
    for q in(poly or ((x1,y1),(x2,y1),(x2,y2),(x1,y2))): o.Append(mm(q[0]),mm(q[1]))
    z.SetZoneName(name)
    if keep:
        z.SetIsRuleArea(True); z.SetDoNotAllowTracks(True); z.SetDoNotAllowVias(True); z.SetDoNotAllowCopperPour(True); z.SetDoNotAllowPads(False); z.SetDoNotAllowFootprints(False)
    else:
        z.SetNet(net(netn)); z.SetLocalClearance(mm(.2)); z.SetMinThickness(mm(.2)); z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL); z.SetThermalReliefGap(mm(.2)); z.SetThermalReliefSpokeWidth(mm(.3)); z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
    b.Add(z)
zone(*ANT,[pcbnew.F_Cu,pcbnew.B_Cu],keep=True,name='ANTENNA')
zone(.0,ISO[0],BW,ISO[1],[pcbnew.F_Cu,pcbnew.B_Cu],keep=True,name='ISOLATION')
zone(0,0,0,0,[pcbnew.F_Cu],'L_LP',name='Q1_HEAT',poly=[(25.6,40.6+DY),(31.5,40.6+DY),(31.5,46.6+DY),(25.6,46.6+DY)])
def text(t,x,y,s,a=0,front=False):
    q=pcbnew.PCB_TEXT(b); q.SetText(t); q.SetPosition(V(x,y)); q.SetLayer(pcbnew.F_SilkS if front else pcbnew.B_SilkS); q.SetMirrored(not front); q.SetTextSize(V(s,s)); q.SetTextThickness(mm(s*.15)); q.SetTextAngleDegrees(a); b.Add(q)
text('+',2.3,12.5,.9,front=True); text('-',4.3,12.5,.9,front=True); text('+',2.3,16.9,1.3); text('-',4.3,16.9,1.3); text('BATTERY 3.7V',9.5,14.9,1.0)
for i,s in enumerate(('GND','CTS','','TXD','RXD','RTS')): s and text(s,4.3,20.4+2.54*i,.8)
text('PHONE LINE\nHIGH VOLTAGE',22,37+DY,1.5); text('B7 PHONE BRIDGE\n4 x B7   CYW20721  REV A',16,24.5,1.2); text('ISOLATION - KEEP CLEAR',16,25+DY,1.0)
for l,n in((pcbnew.B_Cu,'GND_B'),(pcbnew.F_Cu,'GND_F')): zone(0,0,0,0,[l],'GND',name=n,poly=GNDPOLY)
def tk(n,w,*pt):
    for a,z in zip(pt,pt[1:]):
        t=pcbnew.PCB_TRACK(b); t.SetStart(V(*a)); t.SetEnd(V(*z)); t.SetWidth(mm(w)); t.SetLayer(pcbnew.F_Cu); t.SetNet(net(n)); t.SetLocked(True); b.Add(t)
tk('RF_IO',.2,(12.65,UY-2.45),(12.65,16.0)); tk('RF_IO',.4,(12.65,15.95),(12.65,15.6)); tk('RF_IO',.4,(12.65,15.8),(11.68,15.8))
tk('RF_M',.4,(12.65,14.63),(12.65,13.73)); tk('RF_M',.4,(12.65,14.1),(13.62,14.1))
tk('RF_SW',.5,(12.65,12.76),(12.65,10.88)); tk('RF_SW',.4,(12.65,11.85),(12.16,11.85))
tk('RF_ANT',.5,(12.65,9.92),(12.65,8.95)); tk('RF_ANT',.4,(12.65,8.95),(13.27,8.95)); tk('RF_ANT',1.0,(12.65,8.6),(12.65,7.4)); tk('RF_ANT',.5,(12.65,7.4),(12.65,6.75))
tk('RF_CON',.5,(11.14,11.85),(11.14,11.69),(9.75,10.3))
for l in(pcbnew.F_Cu,pcbnew.B_Cu):      # antenna ground leg to the ground plane
    t=pcbnew.PCB_TRACK(b); t.SetStart(V(14.75,6.75)); t.SetEnd(V(14.75,7.75)); t.SetWidth(mm(.5)); t.SetLayer(l); t.SetNet(net('GND')); t.SetLocked(True); b.Add(t)
# capacitor to resistor, caller number circuit: short, 0.5 mm away from everything
S8=lambda *q:[(x,round(y+UP,3)) for x,y in q]
tk('CTA',.3,*S8((14.14,22.3),(14.9,23.5),(15.3,24.6))); tk('CTB',.3,*S8((18.84,22.3),(18.84,24.6)))
# ground of U9 and D6: down to the free ground band between U6 and U7
tk('GND',.25,*S8((26.85,22.15),(27.8,22.15),(27.8,22.85),(26.95,23.7),(26.85,24.4))); tk('GND',.25,*S8((25.4,22.8),(25.4,23.3),(26.4,23.3),(26.85,23.75)))
for x,y in S8((26.85,24.4),(26.85,25.1)):
    t=pcbnew.PCB_VIA(b); t.SetPosition(V(x,y)); t.SetDrill(mm(.3)); t.SetWidth(mm(.5)); t.SetNet(net('GND')); t.SetLocked(True); b.Add(t)
# ground pins of the two QFN chips: straight to the pad under the chip
for r in('U1','U2'):
    f=[q for q in b.GetFootprints() if q.GetReference()==r][0]; ep=max(f.Pads(),key=lambda q:q.GetSize().x*q.GetSize().y); e=ep.GetPosition()
    for q in f.Pads():
        if q.GetNetname()!='GND' or q.GetNumber()==ep.GetNumber(): continue
        c=q.GetPosition(); h=abs(c.x-e.x)>abs(c.y-e.y); hv=ep.GetSize().x/2-mm(.25); k=lambda u,v:int(v+hv if u>v else v-hv)
        z=pcbnew.VECTOR2I(k(c.x,e.x),c.y) if h else pcbnew.VECTOR2I(c.x,k(c.y,e.y))
        t=pcbnew.PCB_TRACK(b); t.SetStart(c); t.SetEnd(z); t.SetWidth(mm(.18)); t.SetLayer(pcbnew.F_Cu); t.SetNet(net('GND')); t.SetLocked(True); b.Add(t)
# ---- ground fan-out: one via next to every surface GND pad, placed before routing ----
import math
def rot_rect_dist(pad,x,y):
    bb=pad.GetBoundingBox(); dx=max(bb.GetLeft()-x,0,x-bb.GetRight()); dy=max(bb.GetTop()-y,0,y-bb.GetBottom()); return math.hypot(dx,dy)/1e6
pads=[q for q in b.GetPads()]; vias=[]; rf=[t for t in b.GetTracks()]; tr=[]; miss=[]
def segd(px,py,a,z):
    L=(z[0]-a[0])**2+(z[1]-a[1])**2; t=0 if L==0 else max(0,min(1,((px-a[0])*(z[0]-a[0])+(py-a[1])*(z[1]-a[1]))/L)); return math.hypot(px-a[0]-t*(z[0]-a[0]),py-a[1]-t*(z[1]-a[1]))
for q in pads:
    if q.GetNetname()!='GND' or q.GetAttribute()!=pcbnew.PAD_ATTRIB_SMD or q.GetParent().GetReference()=='AE1': continue
    ref=q.GetParent().GetReference()
    if ref in('U1','U2') or (ref,q.GetNumber()) in(('U9','2'),('D6','4')): continue
    c=q.GetPosition(); cx,cy=c.x/1e6,c.y/1e6; best=None
    for r in [i*.1 for i in range(4,27)]:
        for k in range(24):
            x=cx+r*math.cos(k*math.pi/12); y=cy+r*math.sin(k*math.pi/12)
            if not(.7<x<BW-.7 and (7.3 if x<23.3 else 3.6)<y<ISO[0]-.8): continue
            if J3KEEP[0]-.3<x<J3KEEP[2]+.3 and J3KEEP[1]-.3<y<J3KEEP[3]+.3: continue
            X,Y=x*1e6,y*1e6
            if any(rot_rect_dist(o,X,Y)<.25+(.52 if o.GetNetname() in HVN else max(.14,o.GetParent().GetLocalClearance()/1e6+.01,o.GetLocalClearance()/1e6+.01) if o.GetNetname()!='GND' else .1) for o in pads): continue
            if any(math.hypot(x-v[0],y-v[1])<.65 for v in vias): continue
            if any(segd(x,y,(t.GetStart().x/1e6,t.GetStart().y/1e6),(t.GetEnd().x/1e6,t.GetEnd().y/1e6))<t.GetWidth()/2e6+(.77 if t.GetNetname() in HVN else .5) for t in rf): continue
            # stub must clear foreign pads and existing stubs/vias
            if any(rot_rect_dist(o,(cx+(x-cx)*t/8)*1e6,(cy+(y-cy)*t/8)*1e6)<.15+.13 for t in range(9) for o in pads if o.GetNetname()!='GND' and o.GetNetname() not in HVN) or any(rot_rect_dist(o,(cx+(x-cx)*t/8)*1e6,(cy+(y-cy)*t/8)*1e6)<.15+.52 for t in range(9) for o in pads if o.GetNetname() in HVN): continue
            best=(x,y); break
        if best: break
    if not best: miss.append((ref,q.GetNumber())); continue
    vias.append(best)
    v=pcbnew.PCB_VIA(b); v.SetPosition(V(*best)); v.SetDrill(mm(.3)); v.SetWidth(mm(.5)); v.SetNet(net('GND')); v.SetLocked(True); b.Add(v)
    t=pcbnew.PCB_TRACK(b); t.SetStart(c); t.SetEnd(V(*best)); t.SetWidth(mm(.2 if ref in('U1','U2','U5') else .3)); t.SetLayer(pcbnew.F_Cu); t.SetNet(net('GND')); t.SetLocked(True); b.Add(t)
print('ground vias',len(vias),'no room for',miss)
pcbnew.SaveBoard(fn,b); open(f'{K}/{NAME}.kicad_pro','w').write(PRO)
print('parts',len(b.GetFootprints()),'nets',b.GetNetCount())
