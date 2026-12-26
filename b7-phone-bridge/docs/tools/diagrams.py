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
d=S(1400,620,'System overview: wall socket, splitter, wired telephone, B7 Phone Bridge, TalkBand B7')
d.box(40,250,190,120,'Phone socket','in the wall',LINE,LINEL); d.box(320,250,170,120,'Splitter','normal phone\naccessory',LINE,LINEL)
d.box(600,60,250,120,'Wired telephone','still works as before',LINE,LINEL); d.box(600,300,250,170,'B7 Phone Bridge','this board\n32 x 50 mm',SAFE,SAFEL,24,18); d.box(1100,300,250,170,'HUAWEI\nTalkBand B7','talk and listen here',BT,BTL,24,18)
d.arrow((230,310),(320,310),col=LINE,both=True); d.arrow((490,290),(545,290),(545,120),(600,120),col=LINE,both=True); d.arrow((490,330),(545,330),(545,385),(600,385),col=LINE,both=True); d.text(560,415,'RJ11',16,LINE,anchor='start') if 0 else None
d.arrow((850,385),(1100,385),col=BT,both=True,dash='10 8',label='Bluetooth',lp=(975,365),ls=20); d.text(975,415,'10 m design target',16,MUT)
d.box(600,530,200,70,'USB adapter','5 V, USB-C cable',SAFE,BG,19,15); d.arrow((680,530),(680,470),col=SAFE,label='5 V',lp=(695,507),la='start')
d.box(880,530,220,70,'Battery','3.7 V, plugs into BT1',SAFE,BG,19,15); d.arrow((990,530),(990,500),(800,500),(800,470),col=SAFE,both=True)
d.save('01-system-overview')
# 2 ---------------------------------------------------------------- blocks
d=S(1600,900,'Hardware block diagram'); d.rect(20,60,700,810,LINEL,LINE,2,16,'10 7'); d.rect(880,60,700,810,SAFEL,SAFE,2,16,'10 7')
d.text(370,42,'TELEPHONE LINE SIDE - DANGEROUS VOLTAGE',21,LINE,True); d.text(1230,42,'USB SIDE - SAFE LOW VOLTAGE',21,SAFE,True); d.text(800,30,'ISOLATION\nBARRIER',17,INK,True)
B=lambda x,y,w,h,n,s,c: d.box(x,y,w,h,n,s,c,BG,20,15)
B(50,110,170,90,'J1','RJ11 socket',LINE); B(270,110,180,90,'RT1 + D1','fuse and surge\nprotection',LINE); B(500,330,190,90,'BR1','bridge: either\npolarity works',LINE); B(50,240,170,100,'C1 + R1','ring signal\ncoupling',LINE)
B(50,500,190,110,'Q1, R4-R6, C4','holds the line:\nDC loop current',LINE); B(290,500,170,110,'C5 + R40','600 ohm\ntermination',LINE); B(500,500,190,110,'D2','clamp, 18 V',LINE); B(290,690,400,100,'R45, R46, C48','direction bridge: takes our own voice\nout of the receive path',LINE)
B(735,120,130,80,'K1','hook switch',INK); B(735,250,130,80,'U4','ring detect',INK); B(735,470,130,80,'C49, C50','caller number',INK); B(735,590,130,80,'U7','voice in',INK); B(735,740,130,80,'U6','voice out',INK)
B(910,590,180,80,'U5B','amplifier',SAFE); B(910,740,180,80,'U5A','LED driver',SAFE); d.box(1180,250,220,570,'U1\nAC6956C4','Bluetooth\n+ processor\n+ audio\n+ battery charger\n+ 512 KB flash',SAFE,BG,26,18)
B(1450,250,110,90,'Y1','24 MHz',SAFE); B(1450,420,110,90,'J3 / AE1','antenna',BT); B(1450,590,110,90,'D4, SW1','light, button',SAFE); B(910,420,190,100,'BT1 + U8','3.7 V battery,\nprotection',SAFE); B(1450,740,110,80,'J2','USB-C',SAFE)
A=lambda *p,c=INK,**k: d.arrow(*p,col=c,**k)
A((220,155),(270,155),c=LINE,both=True); A((450,155),(735,155),c=LINE); d.ln((595,155),(595,210),col=LINE) if 0 else None
A((735,185),(595,185),(595,330),c=LINE); A((135,200),(135,240),c=LINE); A((220,290),(735,290),c=LINE,label='ringing',lp=(420,280))
d.ln((595,420),(595,460),col=LINE); d.ln((145,460),(690,460),col=LINE); A((145,460),(145,500),c=LINE); A((375,460),(375,500),c=LINE); A((595,460),(595,500),c=LINE); d.text(330,450,'line voltage after the bridge',15,LINE)
d.ln((690,460),(712,460),(712,630),col=LINE); A((712,630),(735,630),c=LINE); d.ln((712,630),(712,780),col=LINE); A((735,780),(712,780),c=LINE); d.arrow((735,760),(690,760),col=LINE); d.arrow((640,690),(640,650),(735,650),col=LINE)
A((1180,150),(865,150),c=SAFE,label='take the line',lp=(1000,140)); d.ln((1180,150),(1240,150),col=SAFE); d.ln((1240,150),(1240,250),col=SAFE)
A((865,290),(1180,290),c=SAFE,label='ring pulses',lp=(1020,280)); A((865,630),(910,630),c=SAFE); A((1090,630),(1180,630),c=SAFE,label='ADC',lp=(1135,620)); A((1180,780),(1090,780),c=SAFE,label='DAC',lp=(1135,770)); A((910,780),(865,780),c=SAFE)
A((1450,295),(1400,295),c=SAFE); A((1400,465),(1450,465),c=BT,both=True); A((1400,635),(1450,635),c=SAFE,both=True); A((1450,780),(1400,780),c=SAFE,both=True,label='USB data',lp=(1408,768-38),la='start'); A((1100,470),(1180,470),c=SAFE,both=True,label='VBAT',lp=(1140,460)); d.ln((1505,820),(1505,850),(1290,850),col=SAFE); A((1290,850),(1290,820),c=SAFE); d.text(1398,843,'5 V, R42, C47',15,SAFE)
d.arrow((330,200),(330,225),(490,225),(490,440),(725,440),(725,500),(735,500),col=LINE);
d.arrow((865,510),(895,510),(895,560),(1180,560),col=SAFE); d.text(1035,550,'U9: caller number',15,SAFE)
d.save('02-hardware-blocks')
# 3 ---------------------------------------------------------------- power
d=S(1500,760,'Power diagram: USB, battery, charger and supplies')
d.box(40,90,190,110,'J2 USB-C','5 V input',SAFE,SAFEL); d.box(310,90,200,110,'R42 + C47','stop voltage peaks\nwhen USB is plugged in',SAFE,BG,21,15); d.rect(600,40,330,440,BG,SAFE,2.5); d.text(765,75,'U1 AC6956C4',24,INK,True)
d.box(630,95,270,100,'Battery charger','up to 200 mA, stops at 4.07 V',SAFE,SAFEL,20,15); d.box(630,330,270,120,'Regulators','3.3 V and 1.3 V',SAFE,SAFEL,20,16)
d.arrow((230,145),(310,145),col=SAFE); d.arrow((510,145),(630,145),col=SAFE,label='LDO_IN',lp=(556,133))
d.box(40,290,190,120,'BT1 battery','one lithium cell\n3.7 V',SAFE,SAFEL); d.box(310,290,200,120,'U8 XB5353A','protection: too full,\ntoo empty, short circuit',SAFE,BG,21,15)
d.arrow((230,350),(310,350),col=SAFE,both=True); d.ln((510,350),(560,350),col=SAFE); d.arrow((560,350),(560,390),(630,390),col=SAFE,label='VBAT',lp=(560,415)); d.ln((765,195),(765,262),(560,262),(560,350),col=SAFE); d.text(650,254,'charging',15,SAFE)
d.box(1060,40,400,110,'VDDIO 3.3 V','output of U7, ring pull-up R2,\nlight, hook switch',SAFE,SAFEL,21,15); d.box(1060,190,400,110,'VA 3.3 V, switched by pin 28','voice amplifier U5: only on\nwhile the line is taken',SAFE,SAFEL,21,15); d.box(1060,340,400,90,'BT_AVDD 1.3 V','radio part of the chip only',SAFE,SAFEL,21,15)
d.ln((900,360),(990,360),col=SAFE); d.arrow((990,360),(990,95),(1060,95),col=SAFE); d.arrow((990,245),(1060,245),col=SAFE); d.arrow((900,410),(1025,410),(1025,385),(1060,385),col=SAFE)
d.rect(40,520,1420,80,'#FFFFFF',LINE,2,12); d.text(750,568,'Never connect +5 V to VBAT. The battery would charge without control and could burn.',21,LINE,True)
d.rect(40,630,1420,100,LINEL,LINE,2,12,'10 7'); d.text(750,670,'The telephone line side takes its own power from the telephone line.',21,INK,True); d.text(750,702,'There is no wire between the two sides. Only light crosses (U4, U6, U7, K1).',18,MUT)
d.save('03-power')
# 4 ---------------------------------------------------------------- audio
d=S(1600,640,'Audio path with echo canceller'); d.rect(500,30,740,580,SAFEL,SAFE,2,16,'10 7'); d.text(870,62,'Software in U1 (8 kHz, 16 bit)',20,SAFE,True)
B=lambda x,y,w,h,n,s,c=SAFE,f=BG: d.box(x,y,w,h,n,s,c,f,20,15)
B(30,240,130,160,'Phone\nline','',LINE,LINEL); B(220,110,220,90,'U7 + U5B + ADC','bridge R45, R46 takes\nout most of our voice',SAFE); B(220,440,220,90,'DAC + U5A + U6','numbers to line voice',SAFE)
B(530,110,150,90,'Subtract','minus echo copy'); B(750,110,190,90,'Echo suppressor','only when you\ntalk alone'); B(1010,110,190,90,'Gain + limiter','LINE_RX_DIG_DB'); B(530,270,220,100,'Echo filter','512 taps = 64 ms,\nlearns the line'); B(820,270,200,100,'Tone detector','busy tone:\nhang up'); B(530,440,190,90,'Limiter + DTMF','protects the line'); B(820,440,200,90,'Lost packet\nrepair','(chip library)')
B(1330,240,230,160,'TalkBand B7','Bluetooth voice link\n(HFP, CVSD)',BT,BTL)
A=lambda *p,**k: d.arrow(*p,**{'col':SAFE,**k})
A((160,280),(190,280),(190,155),(220,155),col=LINE); A((440,155),(530,155)); A((680,155),(750,155)); A((940,155),(1010,155)); A((1200,155),(1290,155),(1290,280),(1330,280),col=BT); A((1330,360),(1290,360),(1290,485),(1020,485),col=BT); A((820,485),(720,485)); A((530,485),(440,485)); A((220,485),(190,485),(190,360),(160,360),col=LINE)
A((625,440),(625,370),label='what we send',lp=(640,412),la='start'); A((605,270),(605,200),label='echo copy',lp=(618,242),la='start'); d.ln((715,155),(715,225),(920,225),col=SAFE); A((920,225),(920,270))
A((330,440),(330,200),col=LINE,dash='8 6',label='rest of the echo',lp=(342,325),la='start'); d.save('04-audio-path')
# 5 ---------------------------------------------------------------- states
d=S(1500,820,'Call state machine'); B=lambda x,y,n,s,c=SAFE,f=SAFEL: d.box(x,y,300,130,n,s,c,f,26,17)
B(100,100,'IDLE','light off (connected)\nslow blink (no headset)'); B(1080,100,'RINGING','headset rings,\nline not taken',BT,BTL); B(1080,560,'ACTIVE','line taken,\nvoice link open',LINE,LINEL); B(100,560,'RELEASE','line released,\nwait 1.5 s')
A=lambda *p,**k: d.arrow(*p,**{'ls':17,**k})
A((400,140),(1080,140),label='ringing 15-70 Hz, two good windows of 0.2 s',lp=(740,128)); A((1080,195),(400,195),label='no ring for 6.5 s: the caller gave up',lp=(740,220))
A((1190,230),(1190,560)); d.text(1175,380,'answer on the B7\nor press the button',17,MUT,anchor='end'); A((1080,625),(400,625),label='hang up on the B7, button, busy tone,',lp=(740,585)); d.text(740,608,'20 s dial tone, or 15 s without voice link',17,MUT)
A((210,560),(210,230),label='1.5 s',lp=(195,400),la='end'); A((340,230),(340,420),(1120,420),(1120,560)); d.text(720,405,'number dialled on the headset, or button pressed',17,MUT); A((1300,230),(1300,300),(1430,300),(1430,760),(250,760),(250,690)); d.text(840,748,'reject on the B7: stay silent until the caller stops (6.5 s without ring)',17,MUT)
d.save('05-call-states')
# 6 ---------------------------------------------------------------- sequence
d=S(1400,1010,'Incoming call, step by step'); X=(220,700,1180); 
for x,n,s,c,f in zip(X,('Telephone line','B7 Phone Bridge','TalkBand B7'),('exchange and caller','software in U1','headset'),(LINE,SAFE,BT),(LINEL,SAFEL,BTL)): d.box(x-140,20,280,80,n,s,c,f); d.ln((x,100),(x,980),col=GRID,sw=3)
def m(y,a,b,t,c=INK,dash=''): d.arrow((X[a],y),(X[b],y),col=c,label=t,lp=((X[a]+X[b])/2,y-10),dash=dash,ls=18)
def n(y,t,i=1): d.rect(X[i]-170,y-24,340,44,GREY,GRID,1.5,8); d.text(X[i],y+5,t,16,INK)
m(150,0,1,'ring voltage (20-50 Hz)',LINE); n(200,'counts pulses, waits for the number'); m(265,1,2,'+CIEV: 3,1  (incoming call)',BT); m(315,1,2,'RING, +CLIP: "number"  (every 3 s)',BT); n(365,'B7 rings',2); m(430,2,1,'ATA  (you answer)',BT); m(480,1,2,'OK, +CIEV: 2,1, +CIEV: 3,0',BT); m(530,1,0,'hook switch closes: line taken',LINE); m(580,1,2,'voice link opens (eSCO, CVSD 8 kHz)',BT)
d.rect(70,615,1260,100,SAFEL,SAFE,2,12,'8 6'); m(675,0,1,'voice',LINE); m(700,1,0,'',LINE); m(675,1,2,'voice, echo removed',BT); m(700,2,1,'',BT)
m(775,2,1,'AT+CHUP  (you hang up)',BT); m(825,1,2,'OK, +CIEV: 3,0, +CIEV: 2,0',BT); m(875,1,0,'hook switch opens: line released',LINE); n(930,'ready again after 1.5 s'); d.save('06-incoming-call')
# 7 ---------------------------------------------------------------- software layers
d=S(1400,760,'Software layers'); 
def row(y,h,t,c,f,items):
    d.rect(30,y,1340,h,f,c,2,14); d.text(50,y+30,t,18,c,True,'start'); w=(1300-20*(len(items)-1))/len(items)
    for i,(a,b) in enumerate(items): d.box(50+i*(w+20),y+45,w,h-62,a,b,c,BG,20,15)
row(20,160,'Our program (this project)',SAFE,SAFEL,[('b7_app.c','start, Bluetooth events,\npins, timers, pairing'),('phone_fsm.c','call logic and button,\ntested on a PC'),('cid.c, numbers.c','caller number, memory,\ntested on a PC'),('battery.c','charging, low battery,\ntested on a PC'),('b7_audio.c','joins voice path\nand signal processing'),('line_dsp.c','echo canceller, tones,\nDTMF, tested on a PC'),('b7_config.h','all settings')])
row(210,150,'Jieli SDK, open part (small changes in b7.patch)',BT,BTL,[('Bluetooth start-up','bt.c, bt_emitter.c'),('Voice path','audio_dec_bt.c,\naudio_aec_demo.c'),('Board file','options and pins')])
row(390,150,'Jieli SDK, closed libraries',MUT,GREY,[('btstack.a','HFP gateway, pairing'),('btctrler.a','radio control'),('media.a','CVSD, mixer, packet repair'),('system.a, cpu.a','FreeRTOS, timers, flash')])
row(570,160,'Hardware',LINE,LINEL,[('AC6956C4','240 MHz processor with\nfloating point'),('Radio','Bluetooth Classic'),('ADC / DAC','voice in and out'),('Pins','hook, ring, voice supply,\nlight, button, caller number')]); d.save('07-software-layers')
# 9 ---------------------------------------------------------------- bench set-up
d=S(1400,560,'First test on the bench, without the real phone line'); d.box(40,170,230,140,'Bench supply','48 V DC\ncurrent limit 50 mA',LINE,LINEL); d.box(380,180,180,80,'1 kohm, 3 W','resistor in series',LINE,BG); d.box(730,120,280,240,'B7 Phone Bridge','J1 pins 2 and 3',SAFE,SAFEL,24,18); d.box(1130,170,230,140,'TalkBand B7','already paired',BT,BTL)
d.arrow((270,220),(380,220),col=LINE); d.arrow((560,220),(730,220),col=LINE,label='J1 pin 3',lp=(665,208)); d.arrow((730,290),(270,290),col=LINE,label='J1 pin 2',lp=(330,280)); d.arrow((1010,240),(1130,240),col=BT,both=True,dash='10 8')
d.box(560,430,220,90,'Volt meter','across J1',INK,BG); d.ln((620,430),(620,220),col=INK,dash='5 5'); d.ln((700,430),(700,290),col=INK,dash='5 5'); d.box(880,430,200,90,'USB adapter','5 V',SAFE,BG); d.arrow((980,430),(980,360),col=SAFE)
d.text(215,400,'After pressing the button: 7-10 V',19,LINE,True); d.text(200,428,'Before: about 48 V',17,MUT); d.save('09-bench-test')
# 10 --------------------------------------------------------------- chart from the simulation
V=[(18,5.31),(25,6.25),(35,7.57),(50,9.52),(80,13.33)]
d=S(1200,620,'Chart: voltage across the telephone line against loop current, circuit simulation'); X=lambda i:110+(i-0)/90*1040; Y=lambda v:520-v/16*430
d.text(110,40,'Voltage across the line while the line is taken (simulated)',22,INK,True,'start')
for v in range(0,17,4): d.ln((110,Y(v)),(1150,Y(v)),col=GRID,sw=1); d.text(98,Y(v)+6,f'{v} V',17,MUT,anchor='end')
for i in range(0,91,10): d.text(X(i),550,str(i),17,MUT)
d.text(630,590,'loop current of the telephone line, mA',18,MUT); d.ln(*[(X(i),Y(v)) for i,v in V],col=LINE,sw=3)
for i,v in V: d.a(f'<circle cx="{X(i):.1f}" cy="{Y(v):.1f}" r="7" fill="{LINE}" stroke="#FFFFFF" stroke-width="2"/>'); d.text(X(i),Y(v)-18,f'{v:.1f} V',18,INK,True)
d.save('10-line-voltage-chart')
# 11 --------------------------------------------------------------- battery states
d=S(1500,700,'Battery logic: states of battery.c'); B=lambda x,y,n,s,c=SAFE,f=SAFEL: d.box(x,y,320,130,n,s,c,f,24,17)
B(40,270,'ON BATTERY','no USB, charger off'); B(590,40,'SMALL CURRENT','60 mA, Bluetooth waits',BT,BTL); B(590,270,'CHARGING','200 mA'); B(1140,270,'FULL','charger holds 4.07 V\nand feeds the board'); B(1140,520,'FAULT','charger off until\nUSB is unplugged',LINE,LINEL); d.box(40,520,320,130,'OFF','deep sleep. Button or USB\nstarts the board',MUT,GREY,24,17)
A=lambda *p,**k: d.arrow(*p,**{'ls':17,**k})
A((200,270),(200,105),(590,105),label='USB in, battery below 3.0 V',lp=(395,92)); A((360,315),(590,315),label='USB in',lp=(475,303)); A((590,365),(360,365),label='USB out',lp=(475,390)); A((750,170),(750,270),label='above 3.05 V',lp=(765,225),la='start'); A((910,335),(1140,335),label='near full, 60 s',lp=(1025,323))
A((910,105),(1480,105),(1480,585),(1460,585),label='longer than 2 h',lp=(1200,92)); A((750,400),(750,585),(1140,585),label='longer than 12 h, or voltage too high',lp=(945,573)); A((200,400),(200,520),label='below 3.3 V for 10 s,',lp=(215,445),la='start'); d.text(215,467,'or button held 6 s',17,MUT,anchor='start')
d.save('11-battery-states')
