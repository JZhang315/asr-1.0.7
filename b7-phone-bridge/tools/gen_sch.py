import re,uuid,os,sys
from design import *
S='/usr/share/kicad/symbols/'
OUT=os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','kicad')
uid=lambda s:str(uuid.uuid5(uuid.NAMESPACE_URL,'b7/'+s)); ROOT=uid('root')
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
    h=(max(len(left),len(right))+1)*G; top=round(h/2/G)*G; o=f'(symbol "{name}" (in_bom yes) (on_board yes) (property "Reference" "{ref}" (at 0 {top+2.54} 0) (effects (font (size 1.27 1.27)))) (property "Value" "{name}" (at 0 {top-h-2.54} 0) (effects (font (size 1.27 1.27)))) (property "Footprint" "" (at 0 0 0) (effects (font (size 1.27 1.27)) hide)) (property "Datasheet" "" (at 0 0 0) (effects (font (size 1.27 1.27)) hide))'
    o+=f'(symbol "{name}_0_1" (rectangle (start {-w} {top}) (end {w} {top-h}) (stroke (width 0.254) (type default)) (fill (type background))))(symbol "{name}_1_1"'
    for side,x,a in((left,-w-2.54,0),(right,w+2.54,180)):
        for i,p in enumerate(side):
            if not p: continue
            nums,nm,ty=p; y=round(top-(i+1)*G,2)
            for k,n in enumerate(nums): o+=f'(pin {ty} line (at {x} {y} {a}) (length 2.54){" hide" if k else ""} (name "{nm}" (effects (font (size 1.27 1.27)))) (number "{n}" (effects (font (size 1.27 1.27)))))'
    return o+'))'
io=lambda n,s,t='bidirectional':([n],s,t)
BTM=box('AC6956C',[([31],'VDDIO 3.3V out','power_out'),([9],'LDO_IN charger 5V','passive'),([10],'VBAT','power_in'),([11],'BT_AVDD 1.3V out','passive'),io(1,'VCOM','passive'),None,io(23,'USBDM'),io(24,'USBDP'),None,io(26,'PA9'),io(27,'PA1'),io(28,'PA0'),io(25,'PA10'),io(20,'PC4'),io(14,'PB1')],
 [io(16,'BT_RF','passive'),io(17,'BT_OSCI','passive'),io(18,'BT_OSCO','passive'),None,io(2,'DACL','output'),io(3,'DACR','output'),io(30,'MIC','input'),None,([4,5,6,7,8,12,13,15,19,21,22,29],'unused GPIO','passive'),None,([32],'DACVSS','passive'),([33],'GND','passive')],15.24)
COD=box('LMV358',[io(3,'INA+','input'),io(2,'INA-','input'),None,io(5,'INB+','input'),io(6,'INB-','input')],[io(1,'OUTA','output'),None,io(7,'OUTB','output'),io(8,'V+','power_in'),io(4,'V-','power_in')],7.62)
PRT=box('XB5353A',[io(3,'VDD','power_in'),io(2,'GND (cell -)','passive'),io(1,'VT','passive')],[([4,5],'VM (out -)','passive')],10.16)
ONE=box('LMV321',[io(1,'IN+','input'),io(3,'IN-','input'),io(2,'V-','power_in')],[io(5,'V+','power_in'),io(4,'OUT','output')],7.62)
DIO=box('BAV99DW',[io(6,'AC1','passive'),io(2,'C1','passive'),io(1,'A1','passive')],[io(3,'AC2','passive'),io(5,'C2','passive'),io(4,'A2','passive')],7.62,'D')
AEB=box('Antenna_IFA',[io(1,'FEED','passive'),io(2,'GND','passive')],[],5.08,'AE')
mos=load('Relay_SolidState','TLP175A').replace('TLP175A','PhotoMOS')
for a,b in(('3','2'),('4','3'),('6','4')): mos=mos.replace(f'(number "{a}"',f'(number "{b}"',1)
op=load('Isolator','LTV-357T').replace('LTV-357T','Opto')
tr=load('Device','Transformer_1P_1S').replace('Transformer_1P_1S','LineTransformer')
for a,b in(('4','6'),('3','4'),('2','3')): tr=tr.replace(f'(number "{a}"',f'(number "{b}"',1)
LOCAL={'AC6956C':BTM,'LMV358':COD,'Antenna_IFA':AEB,'PhotoMOS':mos,'Opto':op,'XB5353A':PRT,'LMV321':ONE,'BAV99DW':DIO}
def symdef(s):
    l,n=s.split(':'); return LOCAL[n] if l=='local' else load(l,n)
def pins(d): return [(float(a),float(b),int(c),n) for a,b,c,n in re.findall(r'\(pin \w+ \w+ \(at ([-\d.]+) ([-\d.]+) (\d+)\).*?\(number "([^"]*)"',d,re.S)]
def xf(x,y,rot):
    for _ in range(rot//90): x,y=-y,x
    return x,-y
f=lambda v:f'{round(v,3):g}'
def main():
    defs={}; o=[]; pinpos={}
    def wire(a,b): o.append(f'(wire (pts (xy {f(a[0])} {f(a[1])}) (xy {f(b[0])} {f(b[1])})) (stroke (width 0) (type default)) (uuid {uid(f"w{a}{b}")}))')
    segs=[]
    for w in WIRES:
        q=[g(*p) for p in w]
        for a,b in zip(q,q[1:]): segs.append((a,b))
    on=lambda p,a,b:min(a[0],b[0])-1e-6<=p[0]<=max(a[0],b[0])+1e-6 and min(a[1],b[1])-1e-6<=p[1]<=max(a[1],b[1])+1e-6
    pw=0
    def lab(net,x,y,ang):
        nonlocal pw
        if net in('GND','+3V3','+5V'):
            pw+=1; defs.setdefault('power:'+net,load('power',net))
            r=0 if (net=='GND' or True) else 0
            o.append(f'(symbol (lib_id "power:{net}") (at {f(x)} {f(y)} {r}) (unit 1) (in_bom yes) (on_board yes) (dnp no) (uuid {uid(f"pw{pw}")}) (property "Reference" "#PWR{pw:03}" (at {f(x)} {f(y)} 0) (effects (font (size 1.27 1.27)) hide)) (property "Value" "{net}" (at {f(x)} {f(y+(3.8 if net=="GND" else -3.4))} 0) (effects (font (size 1 1)))) (property "Footprint" "" (at 0 0 0) (effects (font (size 1.27 1.27)) hide)) (property "Datasheet" "" (at 0 0 0) (effects (font (size 1.27 1.27)) hide)) (pin "1" (uuid {uid(f"pwp{pw}")})) (instances (project "{NAME}" (path "/{ROOT}" (reference "#PWR{pw:03}") (unit 1)))))')
        else: o.append(f'(global_label "{net}" (shape passive) (at {f(x)} {f(y)} {ang}) (effects (font (size 1.1 1.1)) (justify {"right" if ang in(180,270) else "left"})) (uuid {uid(f"l{net}{x}{y}")}))')
    ends=[]; ncs=set()
    for p in P:
        d=symdef(p['sym']); defs.setdefault(p['sym'],d); X,Y=p['sch']; seen={}
        pp=pins(d); assert set(p['nets'])<={n for *_,n in pp},(p['ref'],set(p['nets'])-{n for *_,n in pp})
        tall=len(pp)>6 or p['ref']=='AE1'; xs=[xf(a,b,p['rot']) for a,b,*_ in pp]
        horiz=max(abs(q[0]) for q in xs)>max(abs(q[1]) for q in xs) and not tall
        ymin=min(q[1] for q in xs); ymax=max(q[1] for q in xs)
        if tall: rp=(X,Y+ymin-6.5); vp=(X,Y+ymax+6.5); 
        elif horiz: rp=(X,Y+ymin-(4.6 if ymax-ymin>1 else 3.4)); vp=(X,Y+ymax+(4.6 if ymax-ymin>1 else 3.0))
        else: rp=(X+2.2,Y-1.3); vp=(X+2.2,Y+1.3)
        if p['ref'] in('BR1','Q1'): rp=(X+5,Y-5 if p['ref']=='BR1' else Y-1.3); vp=(X+5,Y-2.6 if p['ref']=='BR1' else Y+1.3)
        if p['ref']=='J1': rp=(X-2,Y-9.5); vp=(X-2,Y+7)
        if p['ref']=='J2': rp=(X-5,Y-21); vp=(X-5,Y+27)
        j='' if (horiz or tall) and p['ref'] not in('BR1','Q1') else (' (justify right)' if p['rot']==90 else ' (justify left)')
        if p['ref']=='D2': rp=(X-2.2,Y-1.3); vp=(X-2.2,Y+1.3); j=' (justify right)'
        lib,n=p['sym'].split(':'); fl={'local':'b7-local'}.get(p['fp'].split(':')[0],p['fp'].split(':')[0])+':'+p['fp'].split(':')[1]
        s=f'(symbol (lib_id "{("b7-local" if lib=="local" else lib)}:{n}") (at {f(X)} {f(Y)} {p["rot"]}) (unit 1) (in_bom yes) (on_board yes) (dnp no) (uuid {uid(p["ref"])})'
        # text angle: keep horizontal
        ta=90 if p['rot'] in(90,270) else 0
        for k,v,q,h in(('Reference',p['ref'],rp,''),('Value',p['val'],vp,''),('Footprint',fl,(X,Y),' hide'),('Datasheet','',(X,Y),' hide'),('MPN',p['mpn'],(X,Y),' hide'),('Description',p['desc'],(X,Y),' hide')):
            s+=f'(property "{k}" "{v}" (at {f(q[0])} {f(q[1])} {ta}) (effects (font (size 1.2 1.2)){j}{h}))'
        s+=''.join(f'(pin "{n}" (uuid {uid(p["ref"]+"p"+n)}))' for *_,n in pp)
        s+=f'(instances (project "{NAME}" (path "/{ROOT}" (reference "{p["ref"]}") (unit 1)))))'; o.append(s)
        for a,b,ang,n in pp:
            dx,dy=xf(a,b,p['rot']); x,y=round(X+dx,3),round(Y+dy,3); net=p['nets'].get(n)
            if (x,y) in seen: assert seen[(x,y)]==net,(p['ref'],n); continue
            seen[(x,y)]=net
            if net is None:
                if (x,y) in ncs: continue
                ncs.add((x,y))
                if not re.search(rf'\(pin no_connect.*?\(number "{n}"',d) or p['ref']=='U1': o.append(f'(no_connect (at {f(x)} {f(y)}) (uuid {uid(p["ref"]+"nc"+n)}))')
                continue
            if any(on((x,y),*sg) for sg in segs): ends.append((x,y)); continue
            # stub outward
            ux,uy=(1 if dx>0 else -1,0) if (abs(dx)>=abs(dy) or (tall and p['ref'] in('U1','U5','AE1'))) else (0,1 if dy>0 else -1)
            if p['ref']=='J2' and n in('A1','S1'): ux,uy=0,1
            e=(x+ux*G,y+uy*G); wire((x,y),e)
            if net=='GND' and uy==0: q=(e[0],e[1]) ; lab(net,*q,0)
            else: lab(net,*e,{(1,0):0,(-1,0):180,(0,-1):90,(0,1):270}[(ux,uy)])
    # junctions at T points
    pts={}
    for a,b in segs:
        for q in(a,b): pts[q]=pts.get(q,0)+1
    for q in ends: pts[q]=pts.get(q,0)+1
    for q,c in pts.items():
        mid=sum(1 for a,b in segs if on(q,a,b) and q not in(a,b))
        if c>=3 or mid: o.append(f'(junction (at {f(q[0])} {f(q[1])}) (diameter 0) (color 0 0 0 0) (uuid {uid(f"j{q}")}))')
    cuts=set(pts)|{g(*q) for q in NETLBL.values()}
    for a,b in segs:
        c=sorted({q for q in cuts if on(q,a,b)}|{a,b},key=lambda q:(abs(q[0]-a[0])+abs(q[1]-a[1])))
        for u,v in zip(c,c[1:]):
            if abs(u[0]-v[0])+abs(u[1]-v[1])>1e-3: wire(u,v)
    for n,q in NETLBL.items():
        x,y=g(*q); o.append(f'(global_label "{n}" (shape passive) (at {f(x)} {f(y)} 90) (effects (font (size 1 1)) (justify left)) (uuid {uid("nl"+n)}))' if n in('L_TIP_F','L_LP','L_LN','L_RING','SA','SB','MP','MN','L_TIP_SW','L_TIP') else f'(global_label "{n}" (shape passive) (at {f(x)} {f(y)} 0) (effects (font (size 1 1)) (justify left)) (uuid {uid("nl"+n)}))')
    txt=lambda t,x,y,s:o.append(f'(text "{t}" (at {f(x*G)} {f(y*G)} 0) (effects (font (size {s} {s}) bold) (justify left bottom)) (uuid {uid("t"+t)}))')
    def rect(x1,y1,x2,y2,k): o.append(f'(rectangle (start {f(x1*G)} {f(y1*G)}) (end {f(x2*G)} {f(y2*G)}) (stroke (width 0.2) (type dash)) (fill (type none)) (uuid {uid("r"+k)}))')
    rect(8,7,69.5,35,'a'); txt('1. TELEPHONE LINE SIDE - dangerous voltage, isolated from USB',9,6.6,2)
    rect(71.5,7,161,38,'b'); txt('Bridge R45, R46, C48: separates the two voice directions',12,31.3,1.5); txt('2. VOICE BY LIGHT: U5A drives the LED of U6 (to line), U5B amplifies U7 (from line)',72,6.6,2)
    rect(8,41,116,100,'c'); txt('CALLER NUMBER: hears the line while it is not taken. C49 and C50 are safety capacitors across the isolation gap',11,87.3,1.5); txt('3. BLUETOOTH CHIP (no module, no Wi-Fi): plays the phone (HFP gateway) for the TalkBand B7',9,40.6,2)
    rect(118,41,161,98,'e'); txt('4. USB-C 5 V, LITHIUM BATTERY, CHARGING AND PROTECTION',119,40.6,2)
    lib=''.join((d.replace(f'(symbol "{k.split(":")[1]}"',f'(symbol "{("b7-local" if k.startswith("local:") else k.split(":")[0])}:{k.split(":")[1]}"',1)) for k,d in defs.items())
    sch=f'(kicad_sch (version 20230121) (generator eeschema) (uuid {ROOT}) (paper "A3") (title_block (title "Wired telephone to HUAWEI TalkBand B7 Bluetooth bridge") (date "2026-12-25") (rev "I")) (lib_symbols {lib})\n'+'\n'.join(o)+'\n(sheet_instances (path "/" (page "1"))))\n'
    open(f'{OUT}/{NAME}.kicad_sch','w').write(sch)
    open(f'{OUT}/b7-local.kicad_sym','w').write('(kicad_symbol_lib (version 20220914) (generator b7gen)\n'+'\n'.join(LOCAL.values())+')\n')
    open(f'{OUT}/sym-lib-table','w').write('(sym_lib_table (version 7)\n (lib (name "b7-local")(type "KiCad")(uri "${KIPRJMOD}/b7-local.kicad_sym")(options "")(descr ""))\n)\n')
    open(f'{OUT}/fp-lib-table','w').write('(fp_lib_table (version 7)\n (lib (name "b7-local")(type "KiCad")(uri "${KIPRJMOD}/b7-local.pretty")(options "")(descr ""))\n)\n')
if __name__=='__main__': main()
