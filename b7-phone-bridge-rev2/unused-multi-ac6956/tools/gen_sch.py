"""Draws the schematic. main() writes the KiCad files; model() returns the same drawing as plain data for the Altium writer."""
import re,uuid,os
from design import *
S='/usr/share/kicad/symbols/'
OUT=os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','kicad')
uid=lambda s:str(uuid.uuid5(uuid.NAMESPACE_URL,'b7r2/'+s)); ROOT=uid('root')
TITLE='Wired telephone to 4 or 7 HUAWEI TalkBand B7 Bluetooth bridge'; REV='2'; DATE='2026-12-25'
def raw(lib,n):
    t=open(f'{S}{lib}.kicad_sym').read(); i=t.index(f'(symbol "{n}"'); d=0
    for j in range(i,len(t)):
        d+=(t[j]=='(')-(t[j]==')')
        if d==0: return t[i:j+1]
def load(lib,n):
    s=raw(lib,n); e=re.search(r'\(extends "([^"]*)"\)',s)
    if e: s=raw(lib,e[1]).replace(f'"{e[1]}"',f'"{n}"',1).replace(f'"{e[1]}_',f'"{n}_')
    return s
def box(name,left,right,w,ref='U'):
    h=(max(len(left),len(right))+1)*G; top=round(h/2/G)*G
    fx='(effects (font (size 1.27 1.27))'
    o=f'(symbol "{name}" (in_bom yes) (on_board yes) (property "Reference" "{ref}" (at 0 {top+2.54} 0) {fx})) (property "Value" "{name}" (at 0 {top-h-2.54} 0) {fx})) (property "Footprint" "" (at 0 0 0) {fx} hide)) (property "Datasheet" "" (at 0 0 0) {fx} hide))'
    o+=f'(symbol "{name}_0_1" (rectangle (start {-w} {top}) (end {w} {round(top-h,2)}) (stroke (width 0.254) (type default)) (fill (type background))))(symbol "{name}_1_1"'
    for side,x,a in((left,-w-2.54,0),(right,w+2.54,180)):
        for i,p in enumerate(side):
            if not p: continue
            n,nm,ty=p; o+=f'(pin {ty} line (at {round(x,2)} {round(top-(i+1)*G,2)} {a}) (length 2.54) (name "{nm}" {fx})) (number "{n}" {fx})))'
    return o+'))'
io=lambda n,s,t='bidirectional':(str(n),s,t)
pas=lambda ns,s:[(n,s,'passive') for n in ns.split()]
BTC=box('AC6956C',[io(10,'VBAT','power_in'),io(9,'LDO_IN charger 5V','passive'),io(31,'VDDIO 3.3V out','power_out'),io(11,'BT_AVDD 1.3V out','passive'),io(1,'VCOM','passive'),None,io(27,'PA1'),io(25,'PA10'),io(26,'PA9'),io(28,'PA0'),io(22,'PC2'),io(14,'PB1 (reset)'),io(7,'PB9'),None,io(20,'PC4 UART2 TX'),io(19,'PC5 UART2 RX'),io(21,'PC3'),io(13,'PB2'),None,io(32,'DACVSS','passive'),io(33,'GND pad','passive')],
 [io(16,'BT_RF','passive'),io(18,'BT_OSCO','passive'),io(17,'BT_OSCI','passive'),None,io(2,'DACL','output'),io(3,'DACR','output'),io(30,'MIC','input'),io(6,'PB10 AMUX2L'),None,io(24,'USBDP'),io(23,'USBDM'),io(12,'PB3'),io(15,'PB0'),None,io(4,'FMIP','passive'),io(5,'PB11'),io(8,'PB8'),io(29,'PC7')],15.24)
SWI=box('HCT4052',[io(13,'1Z','passive'),io(3,'2Z','passive'),None,io(10,'S0','input'),io(9,'S1','input'),None,io(16,'VCC','power_in'),None,io(6,'E#','input'),io(7,'VEE','passive'),io(8,'GND','power_in')],[io(12,'1Y0','passive'),io(5,'2Y1','passive'),io(14,'1Y1','passive'),io(1,'2Y0','passive'),io(15,'1Y2','passive'),io(2,'2Y2','passive'),io(11,'1Y3','passive'),io(4,'2Y3','passive')],10.16)
AMP=box('LMV358',[io(3,'INA+','input'),io(2,'INA-','input'),None,io(5,'INB+','input'),io(6,'INB-','input')],[io(1,'OUTA','output'),None,io(7,'OUTB','output'),io(8,'V+','power_in'),io(4,'V-','power_in')],7.62)
PRT=box('XB5353A',[io(3,'VDD','power_in'),io(2,'GND (cell -)','passive'),io(1,'VT','passive')],[io(4,'VM (out -)','passive'),io(5,'VM (out -)','passive')],10.16)
AEB=box('Antenna_IFA',[io(1,'FEED','passive'),io(2,'GND','passive')],[],5.08,'AE')
mos=load('Relay_SolidState','TLP175A').replace('TLP175A','PhotoMOS')
for a,b in(('3','2'),('4','3'),('6','4')): mos=mos.replace(f'(number "{a}"',f'(number "{b}"',1)
op=load('Isolator','LTV-357T').replace('LTV-357T','Opto')
LOCAL={'AC6956C':BTC,'HCT4052':SWI,'LMV358':AMP,'Antenna_IFA':AEB,'PhotoMOS':mos,'Opto':op,'XB5353A':PRT}
_c={}
def symdef(s):
    if s not in _c: l,n=s.split(':'); _c[s]=LOCAL[n] if l=='local' else load(l,n)
    return _c[s]
def pins(d): return [(float(a),float(b),int(c),n) for a,b,c,n in re.findall(r'\(pin \w+ \w+ \(at ([-\d.]+) ([-\d.]+) (\d+)\).*?\(number "([^"]*)"',d,re.S)]
def xf(x,y,rot):
    for _ in range(rot//90): x,y=-y,x
    return x,-y
f=lambda v:f'{round(v,3):g}'
POWER=('GND','+3V3','+5V','+1V8')
VERT=('L_TIP_F','L_LP','L_LN','L_RING','L_TIP_SW','L_TIP')
FRAMES=[((8,7,80,38),'1. TELEPHONE LINE SIDE - dangerous voltage, isolated from USB',(9,6.6)),((82,7,175,38),'2. VOICE BY LIGHT: U5A adds the voice of all chips and drives U6 (to line), U5B amplifies U7 (from line)',(82.5,6.6)),
 ((177,7,229,38),'3. POLARITY: the called person has answered',(177.5,6.6)),((7,41,62,104.5),'4A. CHIP A: phone line, call logic, watches 1-2',(7.5,40.6)),((63.5,41,118,104.5),'4B. CHIP B: watches 3-4',(64,40.6)),((119.5,41,174,104.5),'4C. CHIP C: watches 5-6',(120,40.6)),((175.5,41,229,104.5),'4D. CHIP D: watch 7',(176,40.6)),
 ((7,107,118,121),'5. BATTERY AND ITS PROTECTION, LIGHT, BUTTON',(7.5,106.6)),((120,107,174,121),'6. ADDING THE VOICE OF ALL CHIPS',(120.5,106.6)),((176,107,229,121),'7. SIGNALS BETWEEN THE CHIPS',(176.5,106.6)),
 ((7,124,113,157),'8. LISTENING while the telephone rests: caller number, over two safety capacitors',(7.5,123.6)),((115,124,185,157),'9. USB-C 5 V: charging, and writing the program into each chip',(116,123.6))]
NOTES=[('Bridge R45, R46, C48: separates the two voice directions',12,31.3,1.5),('Line side: L_... nets. U10 sees the direction of the line voltage.',179,28,1.5),('4 watches: fit only chips A and B. 7 watches: fit all four.',187,130,1.5),('C60 and C61 must be safety capacitors X1/Y2',11,156,1.5)]
def model():
    """parts [(p,X,Y,texts)], wires [(a,b)], labels [(net,x,y,angle)], powers [(net,x,y)], nc [(x,y)], junctions"""
    M=dict(parts=[],wires=[],labels=[],powers=[],nc=[],junctions=[]); segs=[]
    for w in WIRES:
        q=[g(*p) for p in w]
        for a,b in zip(q,q[1:]): segs.append((a,b))
    for w in WIRES2:
        for a,b in zip(w,w[1:]): segs.append((D(*a),D(*b)))
    LB={g(*q):n for n,q in NETLBL.items()}; LB.update({D(*q):n for n,q in NETLBL2.items()})
    on=lambda p,a,b:min(a[0],b[0])-1e-6<=p[0]<=max(a[0],b[0])+1e-6 and min(a[1],b[1])-1e-6<=p[1]<=max(a[1],b[1])+1e-6
    ends=[]; ncs=set()
    for p in P:
        d=symdef(p['sym']); X,Y=p['sch']; seen={}; pp=pins(d); assert set(p['nets'])<={n for *_,n in pp},(p['ref'],set(p['nets'])-{n for *_,n in pp})
        tall=len(pp)>6 or p['ref'].startswith('AE1'); xs=[xf(a,b,p['rot']) for a,b,*_ in pp]
        horiz=max(abs(q[0]) for q in xs)>max(abs(q[1]) for q in xs) and not tall
        ymin=min(q[1] for q in xs); ymax=max(q[1] for q in xs)
        if tall: rp=(X,Y+ymin-5.2); vp=(X,Y+ymax+5.2)
        elif horiz: rp=(X,Y+ymin-(4.6 if ymax-ymin>1 else 3.4)); vp=(X,Y+ymax+(4.6 if ymax-ymin>1 else 3.0))
        else: rp=(X+2.2,Y-1.3); vp=(X+2.2,Y+1.3)
        if p['ref'] in('BR1','Q1'): rp=(X+5,Y-5 if p['ref']=='BR1' else Y-1.3); vp=(X+5,Y-2.6 if p['ref']=='BR1' else Y+1.3)
        if p['ref']=='Q2': rp=(X+4,Y-1.3); vp=(X+4,Y+1.3)
        if p['ref'] in('U15','U25'): rp=(X-5,Y-9.2); vp=(X-5,Y+9.6)
        if p['ref'][:2]=='TP': rp=(X+2,Y-3); vp=(X+2,Y-1)
        if p['ref'][0]=='Y': rp=(X,Y-5.4); vp=(X,Y+6)
        if p['ref']=='J1': rp=(X-2,Y-9.5); vp=(X-2,Y+7)
        if p['ref']=='J2': rp=(X-5,Y-21); vp=(X-5,Y+27)
        j='right' if p['ref'] in('U15','U25') else 'left' if not(horiz or tall or p['ref'][0]=='Y') or p['ref'] in('BR1','Q1','Q2') or p['ref'][:2]=='TP' else 'center'
        if p['rot']==90 and j=='left': j='right'
        if p['ref']=='D2': rp=(X-2.2,Y-1.3); vp=(X-2.2,Y+1.3); j='right'
        M['parts'].append((p,X,Y,rp,vp,j,pp))
        grp={}
        for a,b,ang,n in pp:
            dx,dy=xf(a,b,p['rot']); x,y=round(X+dx,3),round(Y+dy,3); net=p['nets'].get(n)
            if (x,y) in seen: assert seen[(x,y)]==net,(p['ref'],n); continue
            seen[(x,y)]=net
            if net is None:
                if (x,y) not in ncs:
                    ncs.add((x,y))
                    if not re.search(rf'\(pin no_connect[^)]*\)[^#]*?\(number "{n}"',re.sub(r'\)\s*\(pin ',')#(pin ',d)): M['nc'].append((x,y))
                continue
            if any(on((x,y),*sg) for sg in segs): ends.append((x,y)); continue
            ux,uy={0:(-1,0),180:(1,0),90:(0,1),270:(0,-1)}[(ang+p['rot'])%360]      # away from the body
            e=(round(x+ux*G,3),round(y+uy*G,3)); M['wires'].append(((x,y),e))
            if len(pp)>12 and uy==0: grp.setdefault((ux,net),[]).append(e); continue
            if net in POWER: M['powers'].append((net,*e))
            else: M['labels'].append((net,*e,{(1,0):0,(-1,0):180,(0,-1):90,(0,1):270}[(ux,uy)]))
        for (ux,net),es in grp.items():
            es.sort(key=lambda q:q[1]); runs=[[es[0]]]
            for q in es[1:]: runs[-1].append(q) if abs(q[1]-runs[-1][-1][1]-G)<.01 else runs.append([q])
            for r in runs:
                for u,v in zip(r,r[1:]): M['wires'].append((u,v))
                M['junctions']+=r[1:-1]
                if net in POWER: M['powers'].append((net,*(r[-1] if net=='GND' else r[0])))
                else: M['labels'].append((net,*r[0],0 if ux>0 else 180))
    pts={}
    for a,b in segs:
        for q in(a,b): pts[q]=pts.get(q,0)+1
    for q in ends: pts[q]=pts.get(q,0)+1
    for q,c in pts.items():
        if c>=3 or any(on(q,a,b) and q not in(a,b) for a,b in segs): M['junctions'].append(q)
    cuts=set(pts)|set(LB)
    for a,b in segs:
        c=sorted({q for q in cuts if on(q,a,b)}|{a,b},key=lambda q:(abs(q[0]-a[0])+abs(q[1]-a[1])))
        for u,v in zip(c,c[1:]):
            if abs(u[0]-v[0])+abs(u[1]-v[1])>1e-3: M['wires'].append((u,v))
    for q,n in LB.items(): M['labels'].append((n,*q,90 if n in VERT else 0))
    return M
def main():
    os.makedirs(OUT,exist_ok=True); M=model(); defs={}; o=[]
    for a,b in M['wires']: o.append(f'(wire (pts (xy {f(a[0])} {f(a[1])}) (xy {f(b[0])} {f(b[1])})) (stroke (width 0) (type default)) (uuid {uid(f"w{a}{b}")}))')
    for i,(net,x,y) in enumerate(M['powers'],1):
        defs.setdefault('power:'+net,load('power',net)); hd='(effects (font (size 1.27 1.27)) hide)'
        o.append(f'(symbol (lib_id "power:{net}") (at {f(x)} {f(y)} 0) (unit 1) (in_bom yes) (on_board yes) (dnp no) (uuid {uid(f"pw{i}")}) (property "Reference" "#PWR{i:03}" (at {f(x)} {f(y)} 0) {hd}) (property "Value" "{net}" (at {f(x)} {f(y+(3.8 if net=="GND" else -3.4))} 0) (effects (font (size 1 1)){" hide" if net=="GND" else ""})) (property "Footprint" "" (at 0 0 0) {hd}) (property "Datasheet" "" (at 0 0 0) {hd}) (pin "1" (uuid {uid(f"pwp{i}")})) (instances (project "{NAME}" (path "/{ROOT}" (reference "#PWR{i:03}") (unit 1)))))')
    for net,x,y,ang in M['labels']: o.append(f'(global_label "{net}" (shape passive) (at {f(x)} {f(y)} {ang}) (effects (font (size 1.1 1.1)) (justify {"right" if ang in(180,270) else "left"})) (uuid {uid(f"l{net}{x}{y}")}))')
    for x,y in M['nc']: o.append(f'(no_connect (at {f(x)} {f(y)}) (uuid {uid(f"nc{x}{y}")}))')
    for x,y in M['junctions']: o.append(f'(junction (at {f(x)} {f(y)}) (diameter 0) (color 0 0 0 0) (uuid {uid(f"j{x}{y}")}))')
    for p,X,Y,rp,vp,j,pp in M['parts']:
        defs.setdefault(p['sym'],symdef(p['sym'])); lib,n=p['sym'].split(':'); fl={'local':'b7-local'}.get(p['fp'].split(':')[0],p['fp'].split(':')[0])+':'+p['fp'].split(':')[1]
        s=f'(symbol (lib_id "{("b7-local" if lib=="local" else lib)}:{n}") (at {f(X)} {f(Y)} {p["rot"]}) (unit 1) (in_bom yes) (on_board yes) (dnp no) (uuid {uid(p["ref"])})'; ta=90 if p['rot'] in(90,270) else 0; jj='' if j=='center' else f' (justify {j})'
        for k,v,q,h in(('Reference',p['ref'],rp,''),('Value',p['val'],vp,''),('Footprint',fl,(X,Y),' hide'),('Datasheet','',(X,Y),' hide'),('MPN',p['mpn'],(X,Y),' hide'),('Description',p['desc'],(X,Y),' hide')):
            s+=f'(property "{k}" "{v}" (at {f(q[0])} {f(q[1])} {ta}) (effects (font (size 1.2 1.2)){jj}{h}))'
        s+=''.join(f'(pin "{n}" (uuid {uid(p["ref"]+"p"+n)}))' for *_,n in pp)+f'(instances (project "{NAME}" (path "/{ROOT}" (reference "{p["ref"]}") (unit 1)))))'; o.append(s)
    txt=lambda t,x,y,s:o.append(f'(text "{t}" (at {f(x*G)} {f(y*G)} 0) (effects (font (size {s} {s}) bold) (justify left bottom)) (uuid {uid("t"+t)}))')
    for (x1,y1,x2,y2),t,q in FRAMES:
        o.append(f'(rectangle (start {f(x1*G)} {f(y1*G)}) (end {f(x2*G)} {f(y2*G)}) (stroke (width 0.2) (type dash)) (fill (type none)) (uuid {uid("r"+t)}))'); txt(t,*q,2)
    for n in NOTES: txt(*n)
    lib=''.join((d.replace(f'(symbol "{k.split(":")[1]}"',f'(symbol "{("b7-local" if k.startswith("local:") else k.split(":")[0])}:{k.split(":")[1]}"',1)) for k,d in defs.items())
    open(f'{OUT}/{NAME}.kicad_sch','w').write(f'(kicad_sch (version 20230121) (generator eeschema) (uuid {ROOT}) (paper "A2") (title_block (title "{TITLE}") (date "{DATE}") (rev "{REV}")) (lib_symbols {lib})\n'+'\n'.join(o)+'\n(sheet_instances (path "/" (page "1"))))\n')
    open(f'{OUT}/b7-local.kicad_sym','w').write('(kicad_symbol_lib (version 20220914) (generator b7gen)\n'+'\n'.join(LOCAL.values())+')\n')
    open(f'{OUT}/sym-lib-table','w').write('(sym_lib_table (version 7)\n (lib (name "b7-local")(type "KiCad")(uri "${KIPRJMOD}/b7-local.kicad_sym")(options "")(descr ""))\n)\n')
    open(f'{OUT}/fp-lib-table','w').write('(fp_lib_table (version 7)\n (lib (name "b7-local")(type "KiCad")(uri "${KIPRJMOD}/b7-local.pretty")(options "")(descr ""))\n)\n')
if __name__=='__main__': main()
