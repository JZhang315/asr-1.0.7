"""Draws the schematic as a native Altium .SchDoc and checks its connections against design.py. Unit: 10 mil (10 = one 100-mil grid step)."""
import os,sys,struct,collections
from common import *
import ole
BLUE,RED,FILL,BLK=8388608,128,11599871,0
recs=[]; sheet=[0]
def F(k,v): return [] if v in(0,None,'',False) else [(k,v)]
def add(pairs): recs.append(pairs); return len(recs)-1
def nxt(): sheet[0]+=1; return sheet[0]
wires=[]; pins={}; labels=[]; ncs=[]; powers=[]
class C:                                        # one placed part (or one half of a two-part chip)
    def __init__(s,ref,x,y,rot=0,mir=False,part=1,parts=1,lib=None):
        s.ref=ref; s.x,s.y,s.rot,s.mir,s.part=x,y,rot,mir,part; d=PART[ref]; s.d=d; s.k=0
        s.own=add([('RECORD',1),('LibReference',lib or d['sym'].split(':')[1]),('ComponentDescription',d['desc']),('PartCount',parts+1),('DisplayModeCount',1),('IndexInSheet',nxt()),('OwnerPartId',-1),('Location.X',x),('Location.Y',y)]+F('IsMirrored','T' if mir else '')+F('Orientation',rot)+
          [('CurrentPartId',part),('LibraryPath','*'),('SourceLibraryName',NAME+'.SchLib'),('TargetFileName','*'),('UniqueID',uid('sch'+ref+('' if part==1 else str(part)))),('AreaColor',FILL),('Color',RED),('PartIDLocked','T'),('DesignItemId',lib or d['sym'].split(':')[1]),('AllPinCount',0)]+([('ComponentKind',4),('ComponentKindVersion2',4)] if ref=='AE1' else []))
    def t(s,a,b):
        for _ in range(s.rot): a,b=-b,a
        if s.mir: a=-a
        return s.x+a,s.y+b
    gp=None                                     # part that the next lines belong to (two-part chips)
    def g(s,rt,extra):
        s.k+=1; add([('RECORD',rt),('OwnerIndex',s.own),('IsNotAccesible','T'),('IndexInSheet',s.k),('OwnerPartId',s.gp or s.part)]+extra+[('UniqueID',uid(f'{s.ref}{s.part}g{s.k}'))])
    def line(s,*pts,w=1,c=BLUE):
        q=[s.t(*p) for p in pts]; s.g(6,[('LineWidth',w),('Color',c),('LocationCount',len(q))]+[z for i,(a,b) in enumerate(q,1) for z in(F(f'X{i}',a)+F(f'Y{i}',b))])
    def poly(s,*pts,c=BLUE,f=BLUE):
        q=[s.t(*p) for p in pts]; s.g(7,[('LineWidth',1),('Color',c),('AreaColor',f),('IsSolid','T'),('LocationCount',len(q))]+[z for i,(a,b) in enumerate(q,1) for z in(F(f'X{i}',a)+F(f'Y{i}',b))])
    def rect(s,x1,y1,x2,y2):
        (a,b),(c,d)=s.t(x1,y1),s.t(x2,y2); s.g(14,[('Location.X',min(a,c)),('Location.Y',min(b,d)),('Corner.X',max(a,c)),('Corner.Y',max(b,d)),('LineWidth',1),('Color',RED),('AreaColor',FILL),('IsSolid','T')])
    def circ(s,x,y,r): a,b=s.t(x,y); s.g(8,[('Location.X',a),('Location.Y',b),('Radius',r),('SecondaryRadius',r),('LineWidth',1),('Color',RED),('AreaColor',FILL),('IsSolid','T')])
    def pin(s,num,name,x,y,o,L=10,el=4,show=0,part=None,nc=False):
        """x,y = end at the body; o = 0 right 1 up 2 left 3 down (before turning); show 8 name, 16 number"""
        a,b=s.t(x,y); o=(o+s.rot)%4; o={0:2,2:0}.get(o,o) if s.mir else o; dx,dy=((1,0),(0,1),(-1,0),(0,-1))[o]; pt=part or s.part
        i=add([('RECORD',2),('OwnerIndex',s.own),('OwnerPartId',pt),('FormalType',1)]+F('Electrical',el)+[('PinConglomerate',o|show|32),('PinLength',L),('Location.X',a),('Location.Y',b),('Name',name),('Designator',num),('PinPropagationDelay','0.000000E+000'),('UniqueID',uid(f'{s.ref}pin{num}'+('' if s.part==1 else 'b')))])
        if pt==s.part:
            e=(a+dx*L,b+dy*L); pins[(s.ref,num)]=e
            if nc or num not in s.d['nets']: ncs.append(e)
        return s
    def end(s,des,val,val_hidden=False):        # designator, value, footprint link
        d=s.d; dx,dy=des; vx,vy=val
        add([('RECORD',34),('OwnerIndex',s.own),('IndexInSheet',-1),('OwnerPartId',-1),('Location.X',s.x+dx),('Location.Y',s.y+dy),('Color',BLUE),('FontID',2),('Text',s.ref),('Name','Designator'),('ReadOnlyState',1),('UniqueID',uid(s.ref+str(s.part)+'des'))])
        add([('RECORD',41),('OwnerIndex',s.own),('IndexInSheet',-1),('OwnerPartId',-1),('Location.X',s.x+vx),('Location.Y',s.y+vy),('Color',BLUE),('FontID',2)]+F('IsHidden','T' if val_hidden else '')+[('Text',d['val']),('Name','Comment'),('UniqueID',uid(s.ref+str(s.part)+'cmt'))])
        for n,v in(('Suggested part',d['mpn']),('Function',d['desc'])):
            if v: add([('RECORD',41),('OwnerIndex',s.own),('IndexInSheet',-1),('OwnerPartId',-1),('Location.X',s.x),('Location.Y',s.y),('Color',BLUE),('FontID',2),('IsHidden','T'),('Text',v),('Name',n),('UniqueID',uid(s.ref+str(s.part)+n))])
        l=add([('RECORD',44),('OwnerIndex',s.own)]); m=add([('RECORD',45),('OwnerIndex',l),('IndexInSheet',-1),('Description',''),('ModelName',d['fp'].split(':')[1]),('ModelType','PCBLIB'),('DatafileCount',1),('ModelDatafileEntity0',d['fp'].split(':')[1]),('ModelDatafileKind0','PCBLib'),('IsCurrent','T'),('UniqueID',uid(s.ref+str(s.part)+'fp'))])
        add([('RECORD',46),('OwnerIndex',m)]); add([('RECORD',48),('OwnerIndex',m)]); return s
def two(ref,x,y,rot=0,kind=None,des=None,val=None,mir=False):   # two-pin part, pin 1 at the top; ends 20 from the centre
    c=C(ref,x,y,rot,mir); k=kind or ref[0]
    if k=='R': c.rect(-4,-10,4,10)
    elif k=='PTC': c.rect(-4,-10,4,10); c.line((-8,-10),(-6,-10),(6,10),(8,10))
    elif k=='BAT': c.line((0,10),(0,3)); c.line((0,-10),(0,-3)); c.line((-10,3),(10,3)); c.line((-5,-3),(5,-3),w=2); c.line((-10,8),(-4,8)); c.line((-7,11),(-7,5))
    elif k=='C': c.line((0,10),(0,2)); c.line((0,-10),(0,-2)); c.line((-8,2),(8,2),w=2); c.line((-8,-2),(8,-2),w=2)
    elif k in('D','Z','LED','TVS'):
        c.line((0,10),(0,-10)); c.poly((-6,-5),(6,-5),(0,5))
        if k=='TVS': c.line((-8,5),(8,5),w=2); c.line((-8,-5),(8,-5),w=2)
        else: c.line(*([(-8,3),(-6,5),(6,5),(8,7)] if k=='Z' else [(-6,5),(6,5)]),w=2)
        if k=='LED': c.line((8,-2),(14,4)); c.line((8,-7),(14,-1)); c.poly((14,4),(10,3),(13,0)); c.poly((14,-1),(10,-2),(13,-5))
    c.pin('1','1',0,10,1); c.pin('2','2',0,-10,3)
    h=rot%2; return c.end(des or ((-18,8) if h else (10,2)),val or ((-18,-18) if h else (10,-10)))
def W(*pts): 
    for a,b in zip(pts,pts[1:]): assert a[0]==b[0] or a[1]==b[1],(a,b); 
    wires.append(pts)
def N(t,x,y,o=0): labels.append((t,x,y)); add([('RECORD',25),('IndexInSheet',nxt()),('OwnerPartId',-1),('Location.X',x),('Location.Y',y)]+F('Orientation',o)+[('Color',RED),('FontID',2),('Text',t),('UniqueID',uid(f'lbl{t}{x}{y}'))])
def PW(t,x,y):
    powers.append((t,x,y)); g=t=='GND'
    add([('RECORD',17),('IndexInSheet',nxt()),('OwnerPartId',-1),('Style',4 if g else 2),('ShowNetName','F' if g else 'T'),('Location.X',x),('Location.Y',y),('Orientation',3 if g else 1),('Color',RED),('FontID',2),('Text',t),('UniqueID',uid(f'pw{t}{x}{y}'))])
def TXT(s,x,y,f=2,c=BLUE): add([('RECORD',4),('IndexInSheet',nxt()),('OwnerPartId',-1),('Location.X',x),('Location.Y',y),('Color',c),('FontID',f),('Text',s),('UniqueID',uid(f'txt{x}{y}'))])
def FRAME(x1,y1,x2,y2,c=BLUE): add([('RECORD',6),('IndexInSheet',nxt()),('OwnerPartId',-1),('LineWidth',1),('LineStyle',1),('Color',c),('LocationCount',5)]+[z for i,(x,y) in enumerate(((x1,y1),(x2,y1),(x2,y2),(x1,y2),(x1,y1)),1) for z in((f'X{i}',x),(f'Y{i}',y))]+[('UniqueID',uid(f'fr{x1}{y1}'))])
def opto(ref,x,y,mir=False,ac=False):
    c=C(ref,x,y,0,mir); c.rect(-30,-20,30,20)
    if ac: c.line((-30,10),(-10,10),(-10,-10),(-30,-10)); c.line((-22,10),(-22,-10)); c.poly((-15,-3),(-5,-3),(-10,5)); c.line((-15,5),(-5,5)); c.poly((-27,3),(-17,3),(-22,-5)); c.line((-27,-5),(-17,-5))
    else: c.line((-30,10),(-16,10),(-16,-10),(-30,-10)); c.poly((-22,4),(-10,4),(-16,-5)); c.line((-22,-5),(-10,-5),w=2)
    c.line((-3,2),(4,2)); c.poly((4,2),(1,4),(1,0)); c.line((-3,-4),(4,-4)); c.poly((4,-4),(1,-2),(1,-6))
    c.line((12,8),(12,-8),w=2); c.line((12,3),(22,10),(30,10)); c.line((12,-3),(22,-10),(30,-10)); c.poly((22,-10),(17,-9),(20,-5))
    c.pin('1','A',-30,10,2,show=16); c.pin('2','K',-30,-10,2,show=16); c.pin('4','C',30,10,0,show=16); c.pin('3','E',30,-10,0,show=16); return c.end((-30,23),(-30,-32))
G=10
# ================================================================== 1. telephone line
A=lambda x,y:(x,y+20)
c=C('J1',85,890+20); c.rect(-25,-40,25,50)
for n,y,nm in(('4',30,'NC'),('3',10,'TIP'),('2',-10,'RING'),('1',-30,'NC')): c.pin(n,nm,25,y,0,20,show=24)
c.end((-25,53),(-25,-52))
W(A(130,900),A(150,900),A(150,980),A(170,980)); two('RT1',*A(190,980),1,'PTC',des=(-20,12),val=(-40,-22)); W(A(130,880),A(150,880),A(150,760),A(600,760),A(600,830))
W(A(210,980),A(440,980)); two('D1',*A(240,870),2,'TVS'); W(A(240,890),A(240,980)); W(A(240,850),A(240,760))
two('C1',*A(320,940)); W(A(320,960),A(320,980)); two('R1',*A(320,890)); W(A(320,920),A(320,910)); W(A(320,870),A(320,860),A(350,860)); opto('U4',*A(390,850),ac=True); W(A(350,840),A(320,840),A(320,760))
W(A(430,860),A(510,860)); N('RING_DET',*A(470,860)); two('R2',*A(460,890)); W(A(460,870),A(460,860)); PW('+3V3',*A(460,910)); W(A(430,840),A(440,840)); PW('GND',*A(440,840))
c=C('K1',*A(480,990)); c.rect(-30,-20,30,20); c.line((-30,10),(-10,10),(-10,0)); c.poly((-15,4),(-5,4),(-10,-3)); c.line((-15,-3),(-5,-3),w=2); c.line((-10,-3),(-10,-6),(0,-6),(0,10),(30,10)); c.line((8,3),(8,-3)); c.line((-30,-10),(12,-10),(12,-4),(24,-4)); c.line((12,2),(24,2)); c.line((24,-4),(24,-10),(30,-10))
c.pin('1','A',-30,10,2,show=16); c.pin('2','K',30,10,0,show=16); c.pin('4','D1',-30,-10,2,show=16); c.pin('3','D2',30,-10,0,show=16); c.end((-30,23),(0,23))
two('R3',*A(370,1000),1); W(A(390,1000),A(440,1000)); W(A(350,1000),A(310,1000)); N('HOOK',*A(310,1000)); N('HOOK_A',*A(400,1000)); W(A(520,1000),A(620,1000)); PW('GND',*A(620,1000))
W(A(520,980),A(600,980),A(600,910))
c=C('BR1',*A(600,870)); c.poly((0,30),(30,0),(0,-30),(-30,0),c=RED,f=FILL)
for a,b in((-15,15),(15,15),(-15,-15),(15,-15)): c.poly((a-5,b-4),(a-1,b+5),(a+5,b-1)) if a*b<0 else c.poly((a-5,b-0),(a+1,b-5),(a+4,b+4))
c.pin('2','~',0,30,1,show=16); c.pin('1','~',0,-30,3,show=16); c.pin('3','+',30,0,0,show=16); c.pin('4','-',-30,0,2,show=16); c.end((14,30),(14,-38))
W(A(640,870),A(660,870),A(660,980),A(980,980)); W(A(560,870),A(540,870),A(540,720),A(980,720))
two('D2',*A(690,850),0,'Z'); W(A(690,870),A(690,980)); W(A(690,830),A(690,720))
two('R4',*A(780,940)); W(A(780,960),A(780,980)); two('R5',*A(780,780)); W(A(780,920),A(780,800)); W(A(780,760),A(780,720)); two('C4',*A(740,780),des=(-34,6),val=(-46,-20)); W(A(740,800),A(740,850),A(780,850)); W(A(780,860),A(800,860)); W(A(740,760),A(740,720))
c=C('Q1',*A(830,860)); c.circ(2,0,15); c.line((-20,0),(-5,0)); c.line((-5,9),(-5,-9),w=2); c.line((-5,4),(10,14),(10,20)); c.line((-5,-4),(10,-14),(10,-20)); c.poly((10,-14),(3,-13),(7,-8))
c.pin('1','B',-20,0,2,show=16); c.pin('2','C',10,20,1,show=16); c.pin('3','E',10,-20,3,show=16); c.end((20,2),(20,-10))
W(A(840,890),A(840,980)); two('R6',*A(840,780)); W(A(840,830),A(840,800)); W(A(840,760),A(840,720))
two('C5',*A(910,940)); W(A(910,960),A(910,980)); two('R40',*A(910,780)); W(A(910,920),A(910,800)); W(A(910,760),A(910,720))
two('R41',*A(980,960),des=(8,9),val=(8,-3)); W(A(980,940),A(1000,940)); opto('U7',*A(1040,930)); W(A(1000,920),A(980,920),A(980,720)); W(A(1000,680),A(880,680)); N('L_TXE',*A(890,680)); two('R45',*A(940,700),2,des=(-24,4),val=(-52,-8)); two('R46',*A(860,680),3); W(A(840,680),A(780,680)); N('L_HY',*A(800,680)); two('C48',*A(760,680),3); W(A(740,680),A(690,680)); N('L_RXA',*A(700,680)); TXT('R45, R46, C48: bridge that separates the two voice directions',*A(690,630)); opto('U6',*A(1040,690),mir=True); W(A(960,980),A(960,700),A(1000,700))
for t,x,y in(('L_TIP',152,980),('L_TIP_F',250,980),('L_RING',170,760),('L_TIP_SW',540,980),('L_LP',670,980),('L_LN',560,720),('L_GB',782,900)): N(t,*A(x//10*10,y))
for t,x,y in(('L_RD1',320,920),('L_RD2',320,860),('L_GE',840,820),('L_Z',910,860),('L_RXA',980,940)): N(t,*A(x,y))
# ================================================================== 2. voice
W(A(1080,940),A(1090,940),A(1090,960)); PW('+3V3',*A(1090,960)); W(A(1080,920),A(1130,920)); two('R38',*A(1110,890)); W(A(1110,910),A(1110,920)); PW('GND',*A(1110,870)); two('C24',*A(1150,920),1); W(A(1170,920),A(1230,920)); two('R9',*A(1190,890)); W(A(1190,910),A(1190,920)); W(A(1190,870),A(1190,850)); N('VMID',*A(1190,850))
def opamp(x,y,part):                             # LMV358: part A points left, part B points right; both halves are stored in each
    c=C('U5',x,y,part=part,parts=2,lib='LMV358')
    c.gp=1; c.poly((-30,0),(30,30),(30,-30),c=RED,f=FILL); c.line((18,10),(26,10)); c.line((22,14),(22,6)); c.line((18,-10),(26,-10))
    c.gp=2; c.poly((30,0),(-30,30),(-30,-30),c=RED,f=FILL); c.line((-26,10),(-18,10)); c.line((-22,14),(-22,6)); c.line((-26,-10),(-18,-10))
    for n,nm,a,b,o,L,e,p in(('1','OUT',-30,0,2,10,2,1),('2','-',30,-10,0,10,0,1),('3','+',30,10,0,10,0,1),('4','V-',0,-15,3,15,7,1),('8','V+',0,15,1,15,7,1),('5','+',-30,10,2,10,0,2),('6','-',-30,-10,2,10,0,2),('7','OUT',30,0,0,10,2,2)): c.pin(n,nm,a,b,o,L,el=e,show=16,part=p)
    return c
c=opamp(*A(1270,910),2)
c.end((2,24),(2,-34))
W(A(1230,900),A(1220,900),A(1220,840)); W(A(1220,850),A(1250,850)); two('R11',*A(1270,850),1); W(A(1290,850),A(1330,850),A(1330,910)); W(A(1310,910),A(1350,910)); two('R12',*A(1220,820)); two('C26',*A(1220,770)); W(A(1220,800),A(1220,790)); PW('GND',*A(1220,750))
two('R21',*A(1370,910),1); W(A(1390,910),A(1410,910)); two('C7',*A(1430,910),1); W(A(1450,910),A(1510,910)); two('C8',*A(1470,880)); W(A(1470,900),A(1470,910)); PW('GND',*A(1470,860)); N('ADCP',*A(1480,910))
two('R24',*A(1400,1020)); PW('VA',*A(1400,1040)); two('R25',*A(1400,970)); W(A(1400,1000),A(1400,990)); PW('GND',*A(1400,950)); two('C25',*A(1450,970)); W(A(1400,1000),A(1510,1000)); W(A(1450,990),A(1450,1000)); PW('GND',*A(1450,950)); N('VMID',*A(1480,1000))
for t,x,y in(('RXE',1110,920),('RXP',1200,920),('RXN',1220,860),('RXO',1330,860),('RXG',1220,800),('RXF',1390,910)): N(t,*A(x,y))
W(A(1080,700),A(1160,700)); N('LEDA',*A(1100,700)); W(A(1080,680),A(1100,680),A(1100,610)); W(A(1100,620),A(1180,620)); N('LEDK',*A(1110,620)); two('R37',*A(1100,590)); PW('GND',*A(1100,570)); two('R35',*A(1200,620),3); W(A(1220,620),A(1260,620),A(1260,690),A(1240,690))
c=opamp(*A(1200,700),1)
c.end((-36,18),(-46,-26))
PW('VA',*A(1200,730)); PW('GND',*A(1200,670)); two('C23',*A(1140,770)); PW('VA',*A(1140,790)); PW('GND',*A(1140,750))
W(A(1260,670),A(1310,670)); two('R33',*A(1330,670),3); N('DN',*A(1270,670)); W(A(1240,710),A(1310,710)); two('R34',*A(1330,710),3); N('DP',*A(1250,710)); two('R36',*A(1290,740),2); W(A(1290,720),A(1290,710)); W(A(1290,760),A(1290,780),A(1400,780)); W(A(1400,770),A(1460,770)); N('VB',*A(1310,780))
two('R22',*A(1400,810)); W(A(1400,790),A(1400,770)); PW('VA',*A(1400,830)); two('R23',*A(1400,750)); PW('GND',*A(1400,730)); two('C22',*A(1460,750)); PW('GND',*A(1460,730))
W(A(1350,710),A(1420,710)); W(A(1350,670),A(1420,670)); two('C21',*A(1370,690),des=(9,-3),val=(26,-3)); two('R32',*A(1440,710),3); two('R31',*A(1440,670),3); W(A(1460,710),A(1510,710)); W(A(1460,670),A(1510,670)); N('DACP',*A(1480,710)); N('DACN',*A(1480,670)); N('FP',*A(1380,710)); N('FN',*A(1380,670))
# ================================================================== 3. Bluetooth chip
B=lambda x,y:(x,y-30)
c=C('U1',*B(430,330)); c.rect(-70,-240,70,230); I,O,IO,PS,PO=0,2,1,4,7
for n,nm,y,e in(('10','VBAT',540,7),('31','VDDIO 3.3V out',460,7),('11','BT_AVDD 1.3V out',380,7),('1','VCOM',320,4),('23','USBDM',240,1),('24','USBDP',230,1),('20','PC4',210,1),('14','PB1',160,1),('9','LDO_IN charger 5V',350,7),('28','PA0',120,1),('26','PA9',130,1),('27','PA1',110,1),('25','PA10',100,1)): c.pin(n,nm,-70,y-330,2,20,el=e,show=24)
for n,nm,y,e in(('16','BT_RF',540,4),('17','BT_OSCI',480,4),('18','BT_OSCO',440,4),('2','DACL',390,2),('3','DACR',380,2),('30','MIC',370,0),('32','DACVSS',160,7),('33','GND (pad)',140,7)): c.pin(n,nm,70,y-330,0,20,el=e,show=24)
for i,(n,nm) in enumerate((('4','FMIP'),('5','PB11'),('6','PB10'),('7','PB9'),('8','PB8'),('12','PB3'),('13','PB2'),('15','PB0'),('19','PC5'),('22','PC2'),('21','PC3'),('29','PC7/MIC_BIAS'))): c.pin(n,nm,70,340-i*10-330,0,20,el=1,show=24,nc=True)
c.end((-70,233),(-20,233))
W(B(340,540),B(210,540)); W(B(340,350),B(300,350)); N('LDO_IN',*B(300,350)); two('C14',*B(220,510)); W(B(220,530),B(220,540)); PW('GND',*B(220,490)); two('C30',*B(290,510)); W(B(290,530),B(290,540)); PW('GND',*B(290,490)); N('VBAT',*B(230,540))
W(B(340,460),B(270,460)); PW('+3V3',*B(270,460)); two('C31',*B(300,430)); W(B(300,450),B(300,460)); PW('GND',*B(300,410))
W(B(340,380),B(240,380)); two('C32',*B(240,350)); W(B(240,370),B(240,380)); PW('GND',*B(240,330)); N('BTAVDD',*B(250,380)); W(B(340,320),B(300,320)); two('C33',*B(300,290)); W(B(300,310),B(300,320)); PW('GND',*B(300,270)); N('VCOM',*B(310,320))
for t,y in(('USB_DM',240),('USB_DP',230),('HOOK',130),('VA',120),('RING_DET',110),('VC',100)): W(B(340,y),B(290,y)); N(t,*B(290,y))
W(B(340,210),B(300,210)); N('LED',*B(310,210)); two('R19',*B(280,210),3); W(B(260,210),B(230,210)); N('LED_A',*B(232//10*10,210)); two('D4',*B(210,210),1,'LED',val=(-24,-24)); W(B(190,210),B(180,210)); PW('GND',*B(180,210))
W(B(340,160),B(300,160)); N('BTN',*B(310,160)); c=C('SW1',*B(280,160),0,True); c.circ(-8,0,2); c.circ(8,0,2); c.line((-10,6),(10,6)); c.line((0,6),(0,11)); c.pin('1','1',-10,0,2); c.pin('2','2',10,0,0); c.end((-12,12),(-8,-16)); W(B(260,160),B(250,160)); PW('GND',*B(250,160))
W(B(520,540),B(580,540)); N('RF_CHIP',*B(524//10*10,540)); two('C44',*B(560,510)); W(B(560,530),B(560,540)); PW('GND',*B(560,490)); two('R30',*B(600,540),1); W(B(620,540),B(690,540)); N('RF_ANT',*B(630,540)); two('C45',*B(660,510)); W(B(660,530),B(660,540)); PW('GND',*B(660,490))
two('R44',*B(620,300),3); W(B(600,300),B(550,300)); N('RF_CHIP',*B(550,300)); W(B(640,300),B(700,300)); N('RF_CON',*B(650,300))
c=C('J3',*B(720,300)); c.circ(0,0,8); c.line((-10,0),(0,0)); c.line((-1,-1),(1,-1),(1,1),(-1,1),(-1,-1),w=2); c.line((0,-8),(0,-10)); c.pin('1','IN',-10,0,2,show=16); c.pin('2','EXT',0,-10,3,show=16); c.end((12,2),(12,-10)); PW('GND',*B(720,280))
TXT('Antenna choice, never both:',*B(550,358)); TXT('R44 fitted = J3.  R30 fitted = printed antenna.',*B(550,342))
c=C('AE1',*B(720,540)); c.line((-20,0),(0,0),(0,16),w=2); c.line((-10,26),(0,16),(10,26),(-10,26),w=2); c.pin('1','FEED',-20,0,2,show=16); c.pin('2','GND',0,-10,3,show=16); c.line((0,-10),(0,-4),(12,-4),(12,8),(0,8)); c.end((16,14),(16,2)); PW('GND',*B(720,520))
c=C('Y1',*B(600,460)); c.rect(-10,-4,10,4); c.line((-10,7),(10,7),w=2); c.line((-10,-7),(10,-7),w=2); c.line((0,7),(0,10)); c.line((0,-7),(0,-10)); c.line((14,-10),(14,10)); c.line((14,10),(20,10)); c.line((14,-10),(20,-10))
c.pin('3','3',0,10,1,show=16); c.pin('1','1',0,-10,3,show=16); c.pin('4','4',20,10,0,show=16); c.pin('2','2',20,-10,0,show=16); c.end((56,4),(56,-9))
W(B(520,480),B(600,480)); N('XI',*B(540,480)); W(B(520,440),B(600,440)); N('XO',*B(540,440)); W(B(630,470),B(650,470),B(650,440)); W(B(630,450),B(650,450)); PW('GND',*B(650,440))
for t,y in(('DACP',390),('DACN',380),('ADCP',370)): W(B(520,y),B(580,y)); N(t,*B(540,y))
W(B(520,160),B(540,160),B(540,130)); W(B(520,140),B(540,140)); PW('GND',*B(540,130))
# ================================================================== 4. USB-C
D=lambda x,y:(x,y-20)
c=C('J2',*D(920,430)); c.rect(-40,-120,40,110)
for n,nm,y in(('A4','VBUS',530),('A9','VBUS',520),('B4','VBUS',510),('B9','VBUS',500),('A5','CC1',480),('B5','CC2',470),('A6','D+',450),('B6','D+',440),('A7','D-',420),('B7','D-',410),('A8','SBU1',390),('B8','SBU2',380),('A1','GND',360),('A12','GND',350),('B1','GND',340),('B12','GND',330),('S1','SHIELD',320)): c.pin(n,nm,40,y-430,0,20,show=24)
c.end((-40,113),(-40,-132))
W(D(980,530),D(1010,530),D(1010,500)); PW('+5V',*D(1010,530))
for y in(520,510,500): W(D(980,y),D(1010,y))
W(D(980,480),D(1150,480),D(1150,470)); two('R17',*D(1150,450)); PW('GND',*D(1150,430)); W(D(980,470),D(1090,470),D(1090,460)); two('R18',*D(1090,440)); PW('GND',*D(1090,420)); N('CC1',*D(1110,480)); N('CC2',*D(1050,470))
for a,b,t in((450,440,'USB_DP'),(420,410,'USB_DM')): W(D(980,a),D(1060,a)); W(D(980,b),D(1010,b),D(1010,a)); N(t,*D(1020,a))
W(D(980,360),D(1010,360),D(1010,310)); PW('GND',*D(1010,310))
for y in(350,340,330,320): W(D(980,y),D(1010,y))
# caller number: capacitors and protection (drawn under the line side), amplifier (under the chip)
for y,cc,rr,a,b_,d_ in((690,'C49','R47','L_TIP_F','CTA','CIN'),(630,'C50','R48','L_RING','CTB','CIP')):
    W(A(60,y),A(120,y)); N(a,*A(60,y)); two(cc,*A(140,y),1); W(A(160,y),A(200,y)); N(b_,*A(170,y)); two(rr,*A(220,y),1); W(A(240,y),A(340,y)); N(d_,*A(280,y))
c=C('D6',*A(400,660)); c.rect(-40,-42,40,42); c.pin('6','AC1',-40,30,2,20,show=24); c.pin('3','AC2',-40,-30,2,20,show=24); c.pin('2','C1',40,30,0,20,show=24); c.pin('5','C2',40,10,0,20,show=24); c.pin('1','A1',40,-10,0,20,show=24); c.pin('4','A2',40,-30,0,20,show=24); c.end((-40,45),(0,45))
W(A(460,690),A(480,690),A(480,670),A(460,670)); PW('VC',*A(480,690)); W(A(460,650),A(480,650),A(480,630),A(460,630)); PW('GND',*A(480,630))
TXT('CALLER NUMBER. C49, C50: safety capacitors across the isolation gap. Right of them is the USB side.',*A(60,585))
c=C('U9',*B(690,190)); c.poly((-30,30),(-30,-30),(30,0),c=RED,f=FILL); c.line((-26,10),(-18,10)); c.line((-26,-10),(-18,-10)); c.line((-22,-14),(-22,-6))
c.pin('3','IN-',-30,10,2,10,show=16); c.pin('1','IN+',-30,-10,2,10,show=16); c.pin('4','OUT',30,0,0,10,show=16); c.pin('5','V+',0,15,1,15,el=7,show=16); c.pin('2','V-',0,-15,3,15,el=7,show=16); c.end((14,18),(14,-28))
W(B(650,200),B(610,200)); N('CIN',*B(610,200)); W(B(650,180),B(610,180)); N('CIP',*B(610,180)); W(B(730,190),B(780,190)); N('CID',*B(740,190)); PW('VC',*B(690,220)); PW('GND',*B(690,160))
for x,r,a,b_ in((580,'R49','CIN','CID'),(625,'C56','CIN','CID'),(665,'R50','CIP','CVM'),(710,'R53','CID','CIDC'),(755,'C53','CIDC','ADCP'),(50,'R51','VC','CVM'),(95,'R52','CVM','GND'),(140,'C54','CVM','GND'),(190,'C55','VC','GND')):
    x=x//10*10; two(r,*B(x,105)); W(B(x,125),B(x,135)); PW('VC',*B(x,135)) if a=='VC' else N(a,*B(x,135))
    if b_=='GND': PW('GND',*B(x,85))
    else: W(B(x,85),B(x,75)); N(b_,*B(x,75))
# battery, charger input, protection
PW('+5V',*D(1060,370)); W(D(1060,370),D(1070,370)); two('R42',*D(1090,370),1); W(D(1110,370),D(1210,370)); N('LDO_IN',*D(1160,370)); two('C47',*D(1130,340)); W(D(1130,360),D(1130,370)); PW('GND',*D(1130,320))
two('BT1',*D(1090,230),0,'BAT'); W(D(1090,250),D(1090,270),D(1260,270)); N('VBAT',*D(1210,270)); two('R43',*D(1180,240)); W(D(1180,260),D(1180,270)); W(D(1180,220),D(1180,200)); W(D(1180,210),D(1260,210)); two('C46',*D(1180,180)); W(D(1180,160),D(1180,150)); W(D(1090,210),D(1090,150),D(1260,150)); N('BAT_V',*D(1220,210)); N('BAT_N',*D(1110,150))
c=C('U8',*D(1320,180)); c.rect(-40,-45,40,45); c.pin('3','VDD',-40,30,2,20,el=7,show=24); c.pin('1','VT',-40,0,2,20,show=24,nc=True); c.pin('2','GND (cell -)',-40,-30,2,20,show=24); c.pin('5','VM (out -)',40,10,0,20,show=24); c.pin('4','VM (out -)',40,-10,0,20,show=24); c.end((-40,48),(0,48))
W(D(1380,190),D(1400,190),D(1400,150)); W(D(1380,170),D(1400,170)); PW('GND',*D(1400,150))
# ================================================================== frames and notes
FRAME(30,565,1040,1088,255); FRAME(1040,565,1525,1088); FRAME(30,35,800,555); FRAME(810,110,1525,555)
TXT('1  TELEPHONE LINE SIDE - DANGEROUS VOLTAGE',40,1070,3,255); TXT('2  VOICE CROSSES AS LIGHT (U6, U7)',1050,1070,3); TXT('3  BLUETOOTH CHIP (HFP gateway: plays the phone)',330,42,3); TXT('4  USB-C, LITHIUM BATTERY, CHARGING AND PROTECTION',820,538,3)
TXT('U4, K1, U6 and U7 are the safety barrier: line side left, USB side right.',560,576,2,255)
for i,s in enumerate(('NOTES','- Keep 4 mm between nets L_... and all other nets (rule "Isolation_LINE_to_USB_side").','- Never join +5V and VBAT: the battery would charge without control.','- The chip makes 3.3 V (VDDIO) and 1.3 V (BT_AVDD). Pin 28 switches the voice supply VA.','- R30, C44 and C45 stay empty (C44 and C45: antenna tuning).','- U6 and U7: gain rank B (130-260 %).')): TXT(s,1190,470-i*16,4 if not i else 2)
# ------------------------------------------------------------------ connection check
seg=[(a,b) for w in wires for a,b in zip(w,w[1:])]; on=lambda p,a,b:min(a[0],b[0])<=p[0]<=max(a[0],b[0]) and min(a[1],b[1])<=p[1]<=max(a[1],b[1])
par_={}
def find(k):
    par_.setdefault(k,k)
    while par_[k]!=k: k=par_[k]
    return k
def join(a,b): par_[find(a)]=find(b)
ends=[p for w in wires for p in(w[0],w[-1])]
for i,w in enumerate(wires):
    for j,v in enumerate(wires):
        if i<j and any(on(p,a,b) for p in(w[0],w[-1]) for a,b in zip(v,v[1:])) or i<j and any(on(p,a,b) for p in(v[0],v[-1]) for a,b in zip(w,w[1:])): join(('w',i),('w',j))
at=lambda p:[('w',i) for i,w in enumerate(wires) if any(on(p,a,b) for a,b in zip(w,w[1:]))]
hot=collections.defaultdict(list)
for k,p in pins.items(): hot[p].append(('p',k))
for t,x,y in powers: hot[(x,y)].append(('n',t))
for t,x,y in labels: assert at((x,y)),('label not on a wire',t,x,y); hot[(x,y)].append(('n',t))
for p,L in hot.items():
    for q in L+at(p): join(L[0],q)
for a in [x for x in list(par_) if x[0]=='n']: find(a)
name=collections.defaultdict(set); got={}
for k in list(par_):
    if k[0]=='n': name[find(k)].add(k[1])
bad=0
for k,p in pins.items():
    n=name.get(find(('p',k)),set()); want=PART[k[0]]['nets'].get(k[1])
    if (want is None and (n or at(p))) or (want is not None and n!={want}): print('WRONG',k,'has',n,'needs',want); bad+=1
miss=[(r,n) for r,d in PART.items() for n in d['nets'] if (r,n) not in pins]; assert not miss,miss
print('schematic check: pins',len(pins),'connected',sum(1 for k in pins if k[1] in PART[k[0]]['nets']),'wrong',bad,'unused pins marked',len(ncs)); assert not bad
# ------------------------------------------------------------------ wires, junctions, no-connect marks
for i,w in enumerate(wires): add([('RECORD',27),('IndexInSheet',nxt()),('OwnerPartId',-1),('LineWidth',1),('Color',BLUE),('UniqueID',uid(f'wire{i}')),('LocationCount',len(w))]+[z for k,(x,y) in enumerate(w,1) for z in((f'X{k}',x),(f'Y{k}',y))])
cnt=collections.Counter(); 
for a,b in seg: cnt[a]+=1; cnt[b]+=1
for p in pins.values(): cnt[p]+=1
for p in list(cnt):
    n=cnt[p]+sum(2 for a,b in seg if on(p,a,b) and p not in(a,b))
    if n>=3: add([('RECORD',29),('IndexInSheet',-1),('OwnerPartId',-1),('Location.X',p[0]),('Location.Y',p[1]),('Color',BLUE)])
for x,y in ncs: add([('RECORD',22),('IndexInSheet',nxt()),('OwnerPartId',-1),('Location.X',x),('Location.Y',y),('Color',255),('Symbol','Thin Cross'),('IsActive','T'),('SuppressAll','T'),('UniqueID',uid(f'nc{x}{y}'))])
# ------------------------------------------------------------------ file
fonts=[(10,'Times New Roman',0),(8,'Arial',0),(12,'Arial',1),(9,'Arial',1)]
ref=ole.blocks(ole.read(os.path.join(T,'blank.PcbDoc'))['FileHeaderSix'])      # only to be sure the template is there
head=[('RECORD',31),('FontIdCount',len(fonts))]
for i,(s,f,b) in enumerate(fonts,1): head+=[(f'Size{i}',s)]+F(f'Bold{i}','T' if b else '')+[(f'FontName{i}',f)]
head+=[('UseMBCS','T'),('IsBOC','T'),('HotSpotGridOn','T'),('HotSpotGridSize',4),('SheetStyle',1),('SystemFont',1),('BorderOn','T'),('TitleBlockOn','T'),('SheetNumberSpaceSize',12),('AreaColor',16317695),('SnapGridOn','T'),('SnapGridSize',10),('VisibleGridOn','T'),('VisibleGridSize',10),('CustomX',1500),('CustomY',950),('CustomXZones',6),('CustomYZones',4),('CustomMarginWidth',20),('Display_Unit',0)]
std="CurrentTime CurrentDate Time Date DocumentFullPathAndName DocumentName ModifiedDate ApprovedBy CheckedBy Author CompanyName DrawnBy Engineer Organization Address1 Address2 Address3 Address4 Title DocumentNumber Revision SheetNumber SheetTotal Rule ImagePath ProjectName Application_BuildNumber".split()
val={'Title':'Wired telephone to HUAWEI TalkBand B7','Revision':'I','SheetNumber':'1','SheetTotal':'1','DocumentNumber':NAME}
par0=[[('RECORD',41),('IndexInSheet',nxt()),('OwnerPartId',-1),('Color',BLUE),('FontID',1),('IsHidden','T'),('Text',val.get(n,'*')),('Name',n),('ReadOnlyState',1),('UniqueID',uid('std'+n))] for n in std]
allr=[head]
def shift(r): return [(k,v+1) if k=='OwnerIndex' else (k,v) for k,v in r]      # the sheet record comes first
np=collections.Counter(r[1][1] for r in recs if r[0]==('RECORD',2))
for i,r in enumerate(recs):
    if r[0]==('RECORD',1): r=[(k,np[i] if k=='AllPinCount' else v) for k,v in r]
    allr.append(shift(r))
allr+=par0
H='Protel for Windows - Schematic Capture Binary File Version 5.0'
hdr=ole.block(par([('HEADER',H),('Weight',len(allr)),('MinorVersion',9),('UniqueID',uid('sheet'))]))
ole.write(os.path.join(OUT,NAME+'.SchDoc'),{'FileHeader':hdr+b''.join(ole.block(par(r)) for r in allr),'Storage':ole.block(par([('HEADER','Icon storage')])),'Additional':ole.block(par([('HEADER',H)]))})
# project file
s=open(os.path.join(T,'blank.PrjPcb'),encoding='utf-8-sig',newline='').read(); docs=''
for i,(f,u,o) in enumerate(((NAME+'.SchDoc',uid('sheet'),0),(NAME+'.PcbDoc','',-1)),1):
    docs+=f'[Document{i}]\r\nDocumentPath={f}\r\nAnnotationEnabled=1\r\nAnnotateStartValue=1\r\nAnnotationIndexControlEnabled=0\r\nAnnotateSuffix=\r\nAnnotateScope=All\r\nAnnotateOrder={o}\r\nDoLibraryUpdate=1\r\nDoDatabaseUpdate=1\r\nClassGenCCAutoEnabled=1\r\nClassGenCCAutoRoomEnabled=0\r\nClassGenNCAutoScope=None\r\nDItemRevisionGUID=\r\nGenerateClassCluster=0\r\nDocumentUniqueId={u}\r\n\r\n'
i=s.index('[Configuration1]'); open(os.path.join(OUT,NAME+'.PrjPcb'),'w',encoding='utf-8-sig',newline='').write(s[:i]+docs+s[i:])
print('written',len(allr),'records')
