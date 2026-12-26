"""Draws the schematic. main() writes the KiCad files; model() returns the same drawing as plain data for the Altium writer."""
import re,uuid,os
from design import *
S='/usr/share/kicad/symbols/'
OUT=os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','kicad')
uid=lambda s:str(uuid.uuid5(uuid.NAMESPACE_URL,'b7r2/'+s)); ROOT=uid('root')
TITLE='Wired telephone to 7 x HUAWEI TalkBand B7 Bluetooth bridge'; REV='2'; DATE='2026-12-25'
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
CC=box('CC2564C',pas('B5','MLDO_IN')+pas('B6','CL1.5_LDO_IN')+[None]+pas('A17 A34 A38 B18 B19 B21 B22 B25','VDD_IO 1.8V')+[None]+pas('A5 A9 B2 B7','MLDO_OUT')+[None]+pas('A2 A3 B15 B26 B27 B35 B36','DIG_LDO_OUT')+[None]+pas('B1','SRAM_LDO_OUT')+pas('A8','ADC_PPA_LDO_OUT')+pas('A7','CL1.5_LDO_OUT')+pas('A12','DCO_LDO_OUT')+[None]+pas('B3','VSS_FREF')+pas('B11','VSS_DCO')+pas('A24 A28','VSS')+pas('A10 A11 B9 B10','NC, to ground')+pas('D1','GND pad'),
 [io('B8','BT_RF'),None,io('B4','XTALP','passive'),io('A4','XTALM','passive'),None,io('A6','nSHUTD','input'),io('A25','SLOW_CLK','input'),None,io('A26','HCI_RX','input'),io('A33','HCI_TX','output'),io('A29','HCI_CTS','input'),io('A32','HCI_RTS','output'),None,io('B32','AUD_CLK'),io('A35','AUD_FSYNC'),io('B34','AUD_IN','input'),io('B33','AUD_OUT','output'),io('B24','TX_DBG','output')]
 +pas('A1 A13 A14 A15 A16 A18 A19 A20 A21 A22 A23 A27 A30 A31 A36 A37 A39 A40 B12 B13 B14 B16 B17 B20 B23 B28 B29 B30 B31','NC'),17.78)
MCU=box('STM32H523CEU6',[io(24,'VDD','power_in'),io(36,'VDD','power_in'),io(48,'VDD','power_in'),io(1,'VBAT','power_in'),io(9,'VDDA','power_in'),io(22,'VCAP','passive'),io(46,'VCAP','passive'),None,io(3,'PC14 OSC32_IN'),io(4,'PC15 OSC32_OUT'),io(5,'PH0 OSC_IN'),io(6,'PH1 OSC_OUT'),None,io(7,'NRST','input'),io(44,'BOOT0','input'),io(45,'PB8'),None,io(34,'PA13 SWDIO'),io(37,'PA14 SWCLK'),io(30,'PA9 USART1_TX'),io(31,'PA10 USART1_RX'),io(32,'PA11 USB_DM'),io(33,'PA12 USB_DP'),None,io(8,'VSSA','passive'),io(23,'VSS','passive'),io(35,'VSS','passive'),io(47,'VSS','passive'),io(49,'GND pad','passive')],
 [io(12,'PA2 USART2_TX'),io(13,'PA3 USART2_RX'),io(10,'PA0 USART2_CTS'),io(11,'PA1 USART2_RTS'),io(21,'PB10'),io(20,'PB2 LSCO'),None,io(14,'PA4 DAC1_OUT1'),io(15,'PA5 DAC1_OUT2'),io(16,'PA6 ADC_INP3'),io(17,'PA7 ADC_INP7'),io(18,'PB0 ADC_INP9'),io(19,'PB1'),None,io(25,'PB12'),io(26,'PB13'),io(27,'PB14'),io(28,'PB15'),io(29,'PA8'),None,io(2,'PC13'),io(38,'PA15'),io(39,'PB3'),io(40,'PB4'),io(41,'PB5'),io(42,'PB6'),io(43,'PB7')],20.32)
LVL=box('AVC4T245',[io(1,'VCCA','power_in'),io(2,'1DIR','input'),io(3,'2DIR','input'),io(4,'1A1'),io(5,'1A2'),io(6,'2A1'),io(7,'2A2'),io(8,'GND','passive')],[io(16,'VCCB','power_in'),io(15,'1OE#','input'),io(14,'2OE#','input'),io(13,'1B1'),io(12,'1B2'),io(11,'2B1'),io(10,'2B2'),io(9,'GND','passive')],10.16)
AMP=box('LMV358',[io(3,'INA+','input'),io(2,'INA-','input'),None,io(5,'INB+','input'),io(6,'INB-','input')],[io(1,'OUTA','output'),None,io(7,'OUTB','output'),io(8,'V+','power_in'),io(4,'V-','power_in')],7.62)
CHG=box('TP4054',[io(4,'VCC','power_in'),io(1,'CHRG','passive'),io(5,'PROG','passive')],[io(3,'BAT','passive'),None,io(2,'GND','power_in')],7.62)
PRT=box('XB5353A',[io(3,'VDD','power_in'),io(2,'GND (cell -)','passive'),io(1,'VT','passive')],[io(4,'VM (out -)','passive'),io(5,'VM (out -)','passive')],10.16)
FIL=box('BPF',[io(2,'IN/OUT','passive'),io(1,'GND','passive')],[io(4,'IN/OUT','passive'),io(3,'GND','passive')],7.62,'FL')
AEB=box('Antenna_IFA',[io(1,'FEED','passive'),io(2,'GND','passive')],[],5.08,'AE')
mos=load('Relay_SolidState','TLP175A').replace('TLP175A','PhotoMOS')
for a,b in(('3','2'),('4','3'),('6','4')): mos=mos.replace(f'(number "{a}"',f'(number "{b}"',1)
op=load('Isolator','LTV-357T').replace('LTV-357T','Opto')
LOCAL={'CC2564C':CC,'STM32H523CEU6':MCU,'AVC4T245':LVL,'LMV358':AMP,'TP4054':CHG,'BPF':FIL,'Antenna_IFA':AEB,'PhotoMOS':mos,'Opto':op,'XB5353A':PRT}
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
FRAMES=[((8,7,80,38),'1. TELEPHONE LINE SIDE - dangerous voltage, isolated from USB',(9,6.6)),((82,7,175,38),'2. VOICE BY LIGHT: U5A drives the LED of U6 (to line), U5B amplifies U7 (from line)',(82.5,6.6)),
 ((177,7,229,38),'3. POLARITY: the called person has answered',(177.5,6.6)),((8,41,123,104),'4. BLUETOOTH CHIP: holds the links to all B7, sends and receives the voice frames',(9,40.6)),
 ((125,41,229,120),'5. CONTROLLER: call logic, voice processing, HFP gateway software',(126,40.6)),((8,107,123,121),'6. BATTERY AND ITS PROTECTION',(9,106.6)),
 ((8,124,113,157),'7. LISTENING while the telephone rests: caller number, over two safety capacitors',(9,123.6)),((115,123,229,157),'8. USB-C 5 V, CHARGER, REGULATORS',(116,122.6))]
NOTES=[('Bridge R45, R46, C48: separates the two voice directions',12,31.3,1.5),('Line side: L_... nets. U10 sees the direction of the line voltage.',179,28,1.5),('C60 and C61 must be safety capacitors X1/Y2',11,156,1.5)]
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
        tall=len(pp)>6 or p['ref'] in('AE1','FL1'); xs=[xf(a,b,p['rot']) for a,b,*_ in pp]
        horiz=max(abs(q[0]) for q in xs)>max(abs(q[1]) for q in xs) and not tall
        ymin=min(q[1] for q in xs); ymax=max(q[1] for q in xs)
        if tall: rp=(X,Y+ymin-5.2); vp=(X,Y+ymax+5.2)
        elif horiz: rp=(X,Y+ymin-(4.6 if ymax-ymin>1 else 3.4)); vp=(X,Y+ymax+(4.6 if ymax-ymin>1 else 3.0))
        else: rp=(X+2.2,Y-1.3); vp=(X+2.2,Y+1.3)
        if p['ref'] in('BR1','Q1'): rp=(X+5,Y-5 if p['ref']=='BR1' else Y-1.3); vp=(X+5,Y-2.6 if p['ref']=='BR1' else Y+1.3)
        if p['ref']=='Q2': rp=(X+4,Y-1.3); vp=(X+4,Y+1.3)
        if p['ref'] in('U11','U12','U14','U15'): rp=(X-5,Y-9.2 if p['ref'] in('U14','U15') else Y-7.6); vp=(X-5,Y+9.6)
        if p['ref'][:2]=='TP': rp=(X+2,Y-3); vp=(X+2,Y-1)
        if p['ref'] in('Y1','Y2'): rp=(X,Y-5.4); vp=(X,Y+6)
        if p['ref']=='J1': rp=(X-2,Y-9.5); vp=(X-2,Y+7)
        if p['ref']=='J2': rp=(X-5,Y-21); vp=(X-5,Y+27)
        j='right' if p['ref'] in('U11','U12','U14','U15') else 'left' if not(horiz or tall or p['ref'] in('Y1','Y2')) or p['ref'] in('BR1','Q1','Q2') or p['ref'][:2]=='TP' else 'center'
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
