"""Draws all diagrams as SVG. Colours: orange = telephone line side (dangerous), green = USB side (safe), violet = Bluetooth."""
import os,sys,re
from html import escape
T=os.path.dirname(os.path.abspath(__file__)); OUT=os.path.join(T,'..','diagrams'); os.makedirs(OUT,exist_ok=True)
INK,MUT,GRID,BG='#1B2B2A','#5A6B69','#D5DEDC','#FFFFFF'
LINE,LINEL,SAFE,SAFEL,BT,BTL,GREY='#C2410C','#FDEFE6','#0F766E','#E6F4F1','#6D3FC0','#F1EBFB','#F3F6F5'
class S:
    def __init__(s,w,h,title): s.w,s.h,s.o,s.t=w,h,[],title
    def a(s,x): s.o.append(x)
    def text(s,x,y,t,size=20,col=INK,b=False,anchor='middle',it=False):
        for i,l in enumerate(t.split('\n')): s.a(f'<text x="{x}" y="{y+i*size*1.25:.1f}" font-size="{size}" fill="{col}" text-anchor="{anchor}"{" font-weight=\"700\"" if b else ""}{" font-style=\"italic\"" if it else ""}>{escape(l)}</text>')
    def rect(s,x,y,w,h,fill=BG,stroke=INK,sw=2,r=10,dash=''): s.a(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{r}" fill="{fill}" stroke="{stroke}" stroke-width="{sw}"{f" stroke-dasharray=\"{dash}\"" if dash else ""}/>')
    def box(s,x,y,w,h,name,sub='',col=SAFE,fill=BG,size=21,ss=16):
        s.rect(x,y,w,h,fill,col,2.5); n=name.count('\n')+1; m=(sub.count('\n')+1) if sub else 0; H=n*size*1.25+m*ss*1.25; t=y+(h-H)/2+size*.95
        s.text(x+w/2,t,name,size,INK,True); sub and s.text(x+w/2,t+n*size*1.25-1,sub,ss,MUT)
    def arrow(s,*p,col=INK,sw=2.5,label='',lp=None,both=False,dash='',ls=16,la='middle'):
        d='M'+' L'.join(f'{x},{y}' for x,y in p); k=col[1:]
        s.a(f'<path d="{d}" fill="none" stroke="{col}" stroke-width="{sw}" marker-end="url(#a{k})"{f" marker-start=\"url(#b{k})\"" if both else ""}{f" stroke-dasharray=\"{dash}\"" if dash else ""}/>')
        if label: x,y=lp or ((p[0][0]+p[-1][0])/2,(p[0][1]+p[-1][1])/2-10); s.text(x,y,label,ls,col if col!=INK else MUT,False,la)
    def ln(s,*p,col=INK,sw=2.5,dash=''): s.a(f'<path d="M{" L".join(f"{x},{y}" for x,y in p)}" fill="none" stroke="{col}" stroke-width="{sw}"{f" stroke-dasharray=\"{dash}\"" if dash else ""}/>')
    def save(s,name):
        body='\n'.join(s.o); cols=set(re.findall(r'url\(#[ab]([0-9A-F]{6})\)',body))
        df=''.join(f'<marker id="a{c}" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto"><path d="M0,0 L10,5 L0,10 z" fill="#{c}"/></marker><marker id="b{c}" viewBox="0 0 10 10" refX="1" refY="5" markerWidth="7" markerHeight="7" orient="auto"><path d="M10,0 L0,5 L10,10 z" fill="#{c}"/></marker>' for c in sorted(cols))
        open(os.path.join(OUT,name+'.svg'),'w').write(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {s.w} {s.h}" width="{s.w}" height="{s.h}" font-family="Arial, Liberation Sans, sans-serif" role="img" aria-label="{escape(s.t)}"><title>{escape(s.t)}</title><defs>{df}</defs><rect width="{s.w}" height="{s.h}" fill="{BG}"/>\n{body}\n</svg>\n')
# 1 ---------------------------------------------------------------- where the board sits
d=S(1500,700,'System overview: wall socket, splitter, wired telephone, B7 Phone Bridge, four TalkBand B7')
d.box(40,290,190,120,'Phone socket','in the wall',LINE,LINEL); d.box(320,290,170,120,'Splitter','normal phone\naccessory',LINE,LINEL)
d.box(600,60,260,120,'Wired telephone','still works as before',LINE,LINEL); d.box(600,300,260,170,'B7 Phone Bridge','this board\n32 x 59 mm',SAFE,SAFEL,24,18)
for i in range(4): d.box(1190,40+i*150,270,110,f'TalkBand B7  no. {i+1}','',BT,BTL,22); d.arrow((860,385),(1020,385),(1020,95+i*150),(1190,95+i*150),col=BT,dash='10 8')
d.arrow((230,350),(320,350),col=LINE,both=True); d.arrow((490,330),(545,330),(545,120),(600,120),col=LINE,both=True); d.arrow((490,370),(545,370),(545,385),(600,385),col=LINE,both=True)
d.text(940,362,'Bluetooth',20,BT); d.text(940,412,'10 m target',16,MUT)
d.box(600,590,200,70,'USB adapter','5 V, USB-C cable',SAFE,BG,19,15); d.arrow((680,590),(680,470),col=SAFE,label='5 V',lp=(695,540),la='start')
d.box(860,590,220,70,'Battery','3.7 V, plugs into BT1',SAFE,BG,19,15); d.arrow((960,590),(960,530),(800,530),(800,470),col=SAFE,both=True)
d.text(1325,640,'All ring. The first one that answers\ngets the call and the voice.',18,INK)
d.save('01-system-overview')
# 2 ---------------------------------------------------------------- blocks
d=S(1700,930,'Hardware block diagram'); d.rect(20,60,700,840,LINEL,LINE,2,16,'10 7'); d.rect(880,60,800,840,SAFEL,SAFE,2,16,'10 7')
d.text(370,42,'TELEPHONE LINE SIDE - DANGEROUS VOLTAGE',21,LINE,True); d.text(1280,42,'USB SIDE - SAFE LOW VOLTAGE',21,SAFE,True); d.text(800,30,'ISOLATION\nBARRIER',17,INK,True)
B=lambda x,y,w,h,n,s,c: d.box(x,y,w,h,n,s,c,BG,20,15)
B(50,110,170,90,'J1','RJ11 socket',LINE); B(270,110,180,90,'RT1 + D1','fuse and surge\nprotection',LINE); B(500,330,190,90,'BR1','bridge: either\npolarity works',LINE); B(50,240,170,100,'C1 + R1','ring signal\ncoupling',LINE)
B(50,500,190,110,'Q1, R4-R6, C4','holds the line:\nDC loop current',LINE); B(290,500,170,110,'C5 + R40','600 ohm\ntermination',LINE); B(500,500,190,110,'D2','clamp, 18 V',LINE); B(290,690,400,100,'R45, R46, C48','direction bridge: takes our own voice\nout of the receive path',LINE)
B(735,120,130,80,'K1','hook switch',INK); B(735,250,130,80,'U4','ring detect',INK); B(735,470,130,80,'C49, C50','caller number',INK); B(735,600,130,80,'U7','voice in',INK); B(735,750,130,80,'U6','voice out',INK)
B(920,470,160,80,'D6 + U9','amplifier',SAFE); B(920,600,160,80,'U5B','amplifier',SAFE); B(920,750,160,80,'U5A','LED driver',SAFE)
d.box(1150,470,170,360,'U2\nES8311','voice converter\n(16 bit, 8 or\n16 kHz)',SAFE,BG,24,16); d.box(1150,110,310,280,'U1\nCYW20721','Bluetooth radio\n+ processor 96 MHz\n+ 1 MB flash, 512 KB RAM\nfor all 4 watches',SAFE,BG,26,17)
B(1520,100,140,80,'Y1','24 MHz',SAFE); B(1520,210,140,80,'J3 / AE1','antenna',BT); B(1520,320,140,80,'D4, SW1','light, button',SAFE)
B(1370,500,140,90,'U11','3.3 V',SAFE); B(1540,500,120,90,'J4','program\nport',SAFE); B(1370,640,140,90,'D7 + Q2','USB or\nbattery',SAFE); B(1540,640,120,90,'J2','USB-C, 5 V',SAFE); B(1370,780,140,90,'BT1 + U8','battery,\nprotection',SAFE); B(1540,780,120,90,'U10','charger',SAFE)
A=lambda *p,c=INK,**k: d.arrow(*p,col=c,**k)
A((220,155),(270,155),c=LINE,both=True); A((450,155),(735,155),c=LINE)
A((735,185),(595,185),(595,330),c=LINE); A((135,200),(135,240),c=LINE); A((220,290),(735,290),c=LINE,label='ringing',lp=(420,280))
d.ln((595,420),(595,460),col=LINE); d.ln((145,460),(712,460),col=LINE); A((145,460),(145,500),c=LINE); A((375,460),(375,500),c=LINE); A((595,460),(595,500),c=LINE); d.text(330,450,'line voltage after the bridge',15,LINE)
d.ln((712,460),(712,640),col=LINE); A((712,640),(735,640),c=LINE); d.ln((712,640),(712,810),col=LINE); A((735,810),(712,810),c=LINE); A((735,770),(690,770),c=LINE); A((640,690),(640,662),(735,662),c=LINE)
d.arrow((330,200),(330,225),(490,225),(490,440),(725,440),(725,500),(735,500),col=LINE)
A((1150,155),(865,155),c=SAFE,label='take the line',lp=(1005,145)); A((865,290),(1150,290),c=SAFE,label='ring pulses',lp=(1005,280))
A((865,510),(920,510),c=SAFE); A((865,640),(920,640),c=SAFE); A((920,790),(865,790),c=SAFE); A((1080,510),(1150,510),c=SAFE); A((1080,640),(1150,640),c=SAFE); A((1150,790),(1080,790),c=SAFE)
A((1235,390),(1235,470),c=SAFE,both=True,label='voice (I2S) + control (I2C)',lp=(1250,436),la='start')
A((1520,140),(1460,140),c=SAFE); A((1460,250),(1520,250),c=BT,both=True); A((1460,360),(1520,360),c=SAFE,both=True); A((1600,500),(1600,440),(1440,440),(1440,390),c=SAFE,both=True)
A((1540,685),(1510,685),c=SAFE); A((1440,640),(1440,590),c=SAFE); A((1600,730),(1600,780),c=SAFE); A((1540,825),(1510,825),c=SAFE); A((1440,780),(1440,730),c=SAFE)
d.save('02-hardware-blocks')
# 3 ---------------------------------------------------------------- power
d=S(1500,800,'Power diagram: USB, battery, charger and supplies')
d.box(40,80,190,110,'J2 USB-C','5 V input',SAFE,SAFEL); d.box(310,80,190,110,'R42 + C47','stop voltage peaks\nwhen USB is plugged in',SAFE,BG,21,15)
d.box(600,80,200,110,'D7','USB feeds the board',SAFE,BG,22,15); d.box(310,270,190,110,'U10 TP4054','charger, about 200 mA,\nswitched by U1',SAFE,SAFEL,21,15); d.box(600,430,200,110,'Q2','battery feeds the board\nonly when USB is out',SAFE,BG,22,15)
d.box(40,430,190,110,'BT1 battery','one lithium cell 3.7 V',SAFE,SAFEL,21,15); d.box(310,430,190,110,'U8 XB5353A','protection: too full,\ntoo empty, short circuit',SAFE,BG,21,15); d.box(880,250,180,120,'U11 ME6211','regulator 3.3 V',SAFE,SAFEL,21,16)
A=lambda *p,**k: d.arrow(*p,**{'col':SAFE,**k})
A((230,135),(310,135)); A((500,135),(600,135)); A((405,190),(405,270)); A((405,380),(405,430),label='charges',lp=(418,412),la='start'); A((230,485),(310,485),both=True); A((500,485),(600,485),label='VBAT',lp=(548,475)); A((700,190),(700,430),label='switches Q2 off',lp=(715,330),la='start',dash='7 6')
d.ln((800,135),(840,135),(840,310),col=SAFE); d.ln((800,485),(840,485),(840,310),col=SAFE); A((840,310),(880,310),label='SYS',lp=(850,235),la='start')
d.box(1160,60,300,100,'U1, U2, U4, U7','+3V3, always on',SAFE,SAFEL,21,15); d.box(1160,190,300,100,'Radio and core of U1','1.2 V, made inside U1 with L1',SAFE,SAFEL,21,15); d.box(1160,320,300,100,'VA: amplifier U5','from U1, only while the line is taken',SAFE,SAFEL,21,15); d.box(1160,450,300,100,'VC: amplifier U9','from U1, only while the line is free',SAFE,SAFEL,21,15)
d.ln((1060,310),(1110,310),col=SAFE); 
for y in (110,240,370,500): A((1110,310),(1110,y),(1160,y))
d.rect(40,590,1420,70,'#FFFFFF',LINE,2,12); d.text(750,633,'Never connect +5 V to VBAT. The battery would charge without control and could burn.',21,LINE,True)
d.rect(40,680,1420,100,LINEL,LINE,2,12,'10 7'); d.text(750,720,'The telephone line side takes its own power from the telephone line.',21,INK,True); d.text(750,752,'There is no wire between the two sides. Light crosses (U4, U6, U7, K1); C49 and C50 are safety capacitors.',18,MUT)
d.save('03-power')
# 4 ---------------------------------------------------------------- audio
d=S(1700,660,'Audio path with echo canceller'); d.rect(500,30,800,600,SAFEL,SAFE,2,16,'10 7'); d.text(900,62,'Program in U1 (8 kHz, 16 bit)',20,SAFE,True)
B=lambda x,y,w,h,n,s,c=SAFE,f=BG: d.box(x,y,w,h,n,s,c,f,20,15)
B(30,250,130,160,'Phone\nline','',LINE,LINEL); B(220,110,220,90,'U7 + U5B + U2 in','bridge R45, R46 takes\nout most of our voice',SAFE); B(220,460,220,90,'U2 out + U5A + U6','numbers to line voice',SAFE)
B(530,110,140,90,'Subtract','minus echo copy'); B(730,110,180,90,'Echo suppressor','only when you\ntalk alone'); B(970,110,160,90,'Gain + limiter','LINE_RX_DIG_DB'); B(1160,110,120,90,'8 to 16','kHz, if the\nwatch can'); B(530,280,210,100,'Echo filter','256 taps = 32 ms,\nlearns the line'); B(800,280,180,100,'Tone detector','busy, dial and\nringing tone'); B(1030,280,220,100,'Delay finder','0 to 64 ms, so that a\nshort filter is enough'); B(530,460,190,90,'Limiter + DTMF','protects the line'); B(1160,460,120,90,'16 to 8','kHz')
B(1430,250,240,160,'TalkBand B7','the one that has\nthe call (HFP voice link,\nmSBC or CVSD)',BT,BTL)
A=lambda *p,**k: d.arrow(*p,**{'col':SAFE,**k})
A((160,290),(190,290),(190,155),(220,155),col=LINE); A((440,155),(530,155)); A((670,155),(730,155)); A((910,155),(970,155)); A((1130,155),(1160,155)); A((1280,155),(1370,155),(1370,300),(1430,300),col=BT); A((1430,360),(1370,360),(1370,505),(1280,505),col=BT); A((1160,505),(720,505)); A((530,505),(440,505)); A((220,505),(190,505),(190,370),(160,370),col=LINE)
A((625,460),(625,380),label='what we send',lp=(640,427),la='start'); A((605,280),(605,200),label='echo copy',lp=(618,250),la='start'); d.ln((700,155),(700,232),(890,232),col=SAFE); A((890,232),(890,280))
A((330,460),(330,200),col=LINE,dash='8 6',label='rest of the echo',lp=(342,335),la='start'); d.save('04-audio-path')
# 5 ---------------------------------------------------------------- states
d=S(1500,820,'Call state machine'); B=lambda x,y,n,s,c=SAFE,f=SAFEL: d.box(x,y,300,130,n,s,c,f,26,17)
B(100,100,'IDLE','light off (a watch is connected)\nslow blink (no watch)'); B(1080,100,'RINGING','all watches ring,\nline not taken',BT,BTL); B(1080,560,'ACTIVE','line taken, one watch\nhas the voice link',LINE,LINEL); B(100,560,'RELEASE','line released,\nwait 1.5 s')
A=lambda *p,**k: d.arrow(*p,**{'ls':17,**k})
A((400,140),(1080,140),label='ringing 15-70 Hz, two good windows of 0.2 s',lp=(740,128)); A((1080,195),(400,195),label='no ring for 6.5 s: the caller gave up',lp=(740,220))
A((1190,230),(1190,560)); d.text(1175,380,'first watch answers,\nor button pressed',17,MUT,anchor='end'); A((1080,625),(400,625),label='hang up on the watch, button, busy tone,',lp=(740,585)); d.text(740,608,'20 s dial tone, or 15 s without voice link',17,MUT)
A((210,560),(210,230),label='1.5 s',lp=(195,400),la='end'); A((340,230),(340,420),(1120,420),(1120,560)); d.text(720,405,'number dialled on a watch, or button pressed',17,MUT)
d.rect(480,650,520,90,BG,GRID,1.5,10); d.text(740,685,'Reject on one watch: only this watch stops ringing.',17,INK); d.text(740,712,'The others and the wired telephone ring on.',17,MUT)
d.save('05-call-states')
# 6 ---------------------------------------------------------------- sequence
d=S(1500,1060,'Incoming call with four watches, step by step'); X=(200,620,1010,1320)
for x,n,s,c,f in zip(X,('Telephone line','B7 Phone Bridge','B7 no. 1','B7 no. 2, 3, 4'),('exchange and caller','program in U1','answers first','ring too'),(LINE,SAFE,BT,BT),(LINEL,SAFEL,BTL,BTL)): d.box(x-125,20,250,80,n,s,c,f); d.ln((x,100),(x,1030),col=GRID,sw=3)
def m(y,a,b,t,c=INK,dash='',mid=None): d.arrow((X[a],y),(X[b],y),col=c,label=t,lp=((X[a]+X[mid if mid else b])/2,y-10),dash=dash,ls=17)
def n(y,t,i=1,w=300): d.rect(X[i]-w/2,y-24,w,44,GREY,GRID,1.5,8); d.text(X[i],y+5,t,16,INK)
m(150,0,1,'ring voltage (15-70 Hz)',LINE); n(200,'counts the pulses')
m(260,1,2,'+CIEV: 2,1  (incoming call)',BT); m(260,1,3,'',BT); m(310,1,2,'RING, +CLIP: "number"',BT); m(310,1,3,'',BT); n(360,'all four ring',2,240); n(360,'all four ring',3,200)
m(425,2,1,'ATA  (you answer here)',BT); m(475,1,2,'OK, call is yours',BT); m(530,1,0,'hook switch closes: line taken',LINE); m(585,1,3,'+CIEV: 2,0  (call is gone: stop ringing)',BT,mid=3); m(635,1,2,'voice link opens',BT)
d.rect(50,670,1090,100,SAFEL,SAFE,2,12,'8 6'); m(730,0,1,'voice',LINE); m(755,1,0,'',LINE); m(730,1,2,'voice, echo removed',BT); m(755,2,1,'',BT); n(725,'no voice link',3,200)
m(830,2,1,'AT+CHUP  (you hang up)',BT); m(880,1,2,'+CIEV: 1,0  (call ended)',BT); m(930,1,0,'hook switch opens: line released',LINE); n(985,'ready again after 1.5 s'); d.save('06-incoming-call')
# 7 ---------------------------------------------------------------- software layers
d=S(1500,960,'Software layers')
def row(y,h,t,c,f,items):
    d.rect(30,y,1440,h,f,c,2,14); d.text(50,y+30,t,18,c,True,'start'); w=(1400-20*(len(items)-1))/len(items)
    for i,(a,b) in enumerate(items): d.box(50+i*(w+20),y+45,w,h-62,a,b,c,BG,19,15)
row(20,150,'Our program, part without chip code: tested on a PC (firmware/src)',SAFE,SAFEL,[('bridge.c','joins everything:\nthe whole behaviour'),('phone_fsm.c','telephone line:\nring, take, dial, button'),('watches.c','who rings,\nwho has the call'),('ag.c','talk with each watch\n(AT commands)'),('progress.c','called person has\nanswered?'),('battery.c','low battery,\nswitch off')])
row(190,150,'Our program, voice: tested on a PC (firmware/src)',SAFE,SAFEL,[('voice.c','connects the\nvoice steps'),('line_dsp.c','echo canceller,\ntones, dialling'),('delay.c','finds the delay\nof the voice path'),('caller_id.c','caller number:\nFSK and DTMF'),('rate.c','8 kHz and\n16 kHz')])
row(360,150,'Our program, chip part (firmware/src/chip)',SAFE,SAFEL,[('main.c','start and\n10 ms clock'),('bt.c','links, pairing,\nvoice link'),('audio.c','samples from and\nto the converter'),('codec.c','settings of U2'),('board.c','pins, battery,\nmemory, sleep'),('chip.h','settings of the\nchip part')])
row(530,140,'Infineon SDK (downloaded by setup.sh)',BT,BTL,[('Bluetooth library','in the chip memory'),('SCO hook','gives us the voice\nof the call'),('Audio record','gives us the line\nwithout a call'),('Hardware drivers','pins, I2C, I2S, ADC,\nflash, sleep'),('ThreadX','tasks and timers')])
row(690,140,'Hardware',LINE,LINEL,[('CYW20721 (U1)','96 MHz processor with\nfloating point'),('Radio','Bluetooth Classic,\n4 watches'),('ES8311 (U2)','voice in and out'),('Pins','hook, ring, light, button,\nbattery, charger')])
d.text(750,875,'Rows 1 and 2 have no chip code. They can move to another chip without change.',18,MUT); d.save('07-software-layers')
# 9 ---------------------------------------------------------------- bench set-up
d=S(1400,560,'First test on the bench, without the real phone line'); d.box(40,170,230,140,'Bench supply','48 V DC\ncurrent limit 50 mA',LINE,LINEL); d.box(380,180,180,80,'1 kohm, 3 W','resistor in series',LINE,BG); d.box(730,120,280,240,'B7 Phone Bridge','J1 pins 2 and 3',SAFE,SAFEL,24,18); d.box(1130,170,230,140,'TalkBand B7','already paired',BT,BTL)
d.arrow((270,220),(380,220),col=LINE); d.arrow((560,220),(730,220),col=LINE,label='J1 pin 3',lp=(665,208)); d.arrow((730,290),(270,290),col=LINE,label='J1 pin 2',lp=(330,280)); d.arrow((1010,240),(1130,240),col=BT,both=True,dash='10 8')
d.box(560,430,220,90,'Volt meter','across J1',INK,BG); d.ln((620,430),(620,220),col=INK,dash='5 5'); d.ln((700,430),(700,290),col=INK,dash='5 5'); d.box(880,430,200,90,'USB adapter','5 V',SAFE,BG); d.arrow((980,430),(980,360),col=SAFE)
d.text(215,400,'After pressing the button: 7-10 V',19,LINE,True); d.text(200,428,'Before: about 48 V',17,MUT); d.save('09-bench-test')
# 10 --------------------------------------------------------------- chart from the simulation
V=[(18,5.30),(25,6.25),(35,7.57),(50,9.51),(80,13.32)]
d=S(1200,620,'Chart: voltage across the telephone line against loop current, circuit simulation'); X=lambda i:110+(i-0)/90*1040; Y=lambda v:520-v/16*430
d.text(110,40,'Voltage across the line while the line is taken (simulated)',22,INK,True,'start')
for v in range(0,17,4): d.ln((110,Y(v)),(1150,Y(v)),col=GRID,sw=1); d.text(98,Y(v)+6,f'{v} V',17,MUT,anchor='end')
for i in range(0,91,10): d.text(X(i),550,str(i),17,MUT)
d.text(630,590,'loop current of the telephone line, mA',18,MUT); d.ln(*[(X(i),Y(v)) for i,v in V],col=LINE,sw=3)
for i,v in V: d.a(f'<circle cx="{X(i):.1f}" cy="{Y(v):.1f}" r="7" fill="{LINE}" stroke="#FFFFFF" stroke-width="2"/>'); d.text(X(i),Y(v)-18,f'{v:.1f} V',18,INK,True)
d.save('10-line-voltage-chart')
# 11 --------------------------------------------------------------- programming cable
d=S(1400,640,'Programming cable on J4'); d.box(40,170,220,230,'Computer','runs flash.sh or\nflash.bat',INK,GREY,24,17); d.box(330,170,270,230,'3.3 V serial cable','FTDI TTL-232R-3V3\nor the same pin order',INK,BG,22,16); d.rect(780,90,250,430,SAFEL,SAFE,2.5,10); d.text(905,125,'J4 on the board',21,INK,True)
d.arrow((260,285),(330,285),col=INK,both=True,label='USB',lp=(295,273))
P=[('1  GND','black','#1B2B2A'),('2  CTS','brown','#7A4A21'),('3  not used','red (5 V)','#C0392B'),('4  TXD','orange','#C2410C'),('5  RXD','yellow','#9A7B00'),('6  RTS','green','#1E7F3C')]
for i,(p,w,c) in enumerate(P):
    y=170+i*60; d.ln((600,285),(640,285),(640,y),(740,y),col=c,sw=4) if i!=2 else d.ln((600,285),(640,285),(640,y),(740,y),col=c,sw=2,dash='6 6'); d.a(f'<rect x="740" y="{y-11}" width="22" height="22" rx="{2 if i==0 else 11}" fill="{BG}" stroke="{INK}" stroke-width="2.5"/>'); d.ln((762,y),(790,y),col=INK,sw=2); d.text(800,y+7,p,20,INK,i==0,'start'); d.text(728,y-10,w,15,MUT,anchor='end')
d.box(1130,160,240,130,'RST and GND pads','touch together when the\nscript asks: the chip waits\nfor a program',SAFE,BG,20,15); d.arrow((1130,225),(1030,225),col=SAFE); d.box(1130,330,240,110,'USB-C or battery','must power the board',SAFE,BG,20,15); d.arrow((1130,385),(1030,385),col=SAFE)
d.text(700,580,'Use only a 3.3 V cable. The 5 V wire of the cable is not connected on the board. Unplug the telephone line first.',20,LINE,True); d.save('11-programming-cable')
# 12 --------------------------------------------------------------- four watches
d=S(1500,640,'Who has the call: four watches'); 
R=[('Telephone rings',['rings','rings','rings','rings']),('No. 3 rejects',['rings','rings','silent','rings']),('No. 2 answers',['call is gone','HAS THE CALL','call is gone','call is gone']),('No. 2 hangs up',['ready','ready','ready','ready'])]
for j in range(4): d.text(430+j*280,50,f'B7 no. {j+1}',21,INK,True)
for i,(t,v) in enumerate(R):
    y=80+i*110; d.box(40,y,230,86,t,'',LINE,LINEL,20)
    for j,s in enumerate(v):
        c,f=(SAFE,SAFEL) if s=='HAS THE CALL' else (BT,BTL) if s=='rings' else (MUT,GREY); d.box(310+j*280,y,240,86,s,'voice, hang up, keys' if s=='HAS THE CALL' else '',c,f,20)
d.text(750,560,'Only the watch with the call can talk, hang up and send number keys. The others cannot listen.',19,INK,True); d.text(750,595,'A 5th watch can be paired: it takes the place of the watch that was not used for the longest time.',18,MUT); d.save('12-four-watches')
