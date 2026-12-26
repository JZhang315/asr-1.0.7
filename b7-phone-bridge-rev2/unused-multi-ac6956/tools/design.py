"""Single source of truth for Rev 2: every part, its pins->nets, schematic position and PCB position."""
NAME='b7-phone-bridge'
G=2.54
LX,LY=6,8          # line block origin on the sheet, in 2.54 mm grid units
def g(x,y):
    if x>=45: x+=3   # leave room for text beside C4
    return ((x+LX)*G,(y+LY)*G)
D=lambda x,y:(x*G,y*G)
P=[]
def part(ref,sym,val,fp,nets,sch,rot,pcb,prot,desc='',mpn=''):
    P.append(dict(ref=ref,sym=sym,val=val,fp=fp,nets={str(k):v for k,v in nets.items()},sch=sch,rot=rot,pcb=pcb,prot=prot,desc=desc,mpn=mpn))
R6='Resistor_SMD:R_0603_1608Metric'; R12='Resistor_SMD:R_1206_3216Metric'
C6='Capacitor_SMD:C_0603_1608Metric'; C8='Capacitor_SMD:C_0805_2012Metric'; C12='Capacitor_SMD:C_1206_3216Metric'
# ---- telephone line side (isolated) ----
part('J1','Connector:6P4C','RJ11 6P4C','Connector_RJ:RJ14_Connfly_DS1133-S4_Horizontal',{2:'L_RING',3:'L_TIP'},g(6,10),0,(9.6,73.2),180,'Phone line socket, centre pair used','DS1133-S4 or equal')
part('RT1','Device:Polyfuse','250V 120mA PTC','local:PTC_Radial_P5.08mm',{1:'L_TIP',2:'L_TIP_F'},g(13.5,6),90,(27.6,67.3),0,'Telecom resettable fuse, 250 V','TRF250-120 or equal')
part('D1','Device:D_TVS','P3100SC','Diode_SMD:D_SMB',{1:'L_RING',2:'L_TIP_F'},g(17,13),90,(18.6,68.4),90,'Thyristor surge protector, 275 V standoff','Littelfuse P3100SCLRP (P3100SB is obsolete)')
part('C1','Device:C','100nF 250V X7R',C12,{1:'L_TIP_F',2:'L_RD1'},g(20,8.5),0,(7.5,66.05),180,'Ring coupling')
part('R1','Device:R','22k',R12,{1:'L_RD1',2:'L_RD2'},g(20,12.5),0,(2.9,66.05),180,'Ring current limit')
part('U4','Isolator:LTV-354T','LTV-354T','Package_SO:SO-4_4.4x3.6mm_P2.54mm',{1:'L_RD2',2:'L_RING',3:'GND',4:'RING_DET'},g(24,16),0,(12.0,60),90,'AC-input optocoupler, ring detect','LTV-354T / EL354N')
part('K1','local:PhotoMOS','AQY214S','Package_SO:SO-4_4.4x4.3mm_P2.54mm',{1:'HOOK_A',2:'GND',3:'L_TIP_SW',4:'L_TIP_F'},g(28,3),0,(4.8,60),270,'PhotoMOS 400 V, hook switch','AQY214S / APY214S / GAQY214S')
part('BR1','Diode_Bridge:MB6S','MB6S','Package_TO_SOT_SMD:TO-269AA',{1:'L_RING',2:'L_TIP_SW',3:'L_LP',4:'L_LN'},g(36,12),0,(26.9,72.6),0,'Bridge 600 V','MB6S')
part('D2','Device:D_Zener','SMF18A','Diode_SMD:D_SOD-123F',{1:'L_LP',2:'L_LN'},g(42,15),270,(22.45,76.7),0,'Clamp during hook transition','SMF18A (SOD-123FL)')
part('R4','Device:R','4.7k',R6,{1:'L_LP',2:'L_GB'},g(46,10.5),0,(17.6,76.3),0,'Gyrator bias')
part('R5','Device:R','3.3k',R6,{1:'L_GB',2:'L_LN'},g(46,16.5),0,(17.6,78),0,'Gyrator bias')
part('C4','Device:C','22uF 25V',C12,{1:'L_GB',2:'L_LN'},g(44,16.5),0,(18.4,74),0,'Gyrator filter')
part('Q1','Device:Q_NPN_BCE','BCX56','Package_TO_SOT_SMD:SOT-89-3',{1:'L_GB',2:'L_LP',3:'L_GE'},g(50,14),0,(28.6,78.2),0,'Holds DC loop current','BCX56 (SOT-89)')
part('R6','Device:R','22R 1/4W',R12,{1:'L_GE',2:'L_LN'},g(51,18.5),0,(22.2,79.1),0,'Gyrator emitter')
part('C5','Device:C','10uF 25V',C12,{1:'L_LP',2:'L_Z'},g(54,11),0,(12.2,66.05),0,'DC block for line termination')
part('R40','Device:R','820R 1%',R6,{1:'L_Z',2:'L_LN'},g(54,15),0,(17.6,79.7),0,'Line termination')
part('R41','Device:R','3.3k 1%',R6,{1:'L_LP',2:'L_RXA'},g(60,10.5),0,(21.2,81.1),0,'Receive optocoupler current')
part('U7','local:Opto','EL357N-B','Package_SO:SO-4_4.4x3.6mm_P2.54mm',{1:'L_RXA',2:'L_LN',3:'RXE',4:'+3V3'},g(64,15),0,(29.2,60),90,'Voice line to chip, by light','EL357N(B)(TA)-G or LTV-357T-B')
part('U6','local:Opto','EL357N-B','Package_SO:SO-4_4.4x3.6mm_P2.54mm',{1:'LEDA',2:'LEDK',3:'L_TXE',4:'L_LP'},D(165,17),0,(24.5,60),270,'Voice chip to line, by light','EL357N(B)(TA)-G or LTV-357T-B')
# bridge circuit that separates the two directions: R45 measures our own voice current, R46 + C48 subtract it at the LED of U7
part('R45','Device:R','100R 1%',R6,{1:'L_TXE',2:'L_LN'},D(22,33.5),90,(21.7,63.9),90,'Direction bridge: measures the voice we send')
part('R46','Device:R','1k 1%',R6,{1:'L_TXE',2:'L_HY'},D(38,33.5),90,(22.15,66.9),270,'Direction bridge: subtracts it at U7')
part('C48','Device:C','10uF 10V',C6,{1:'L_HY',2:'L_RXA'},D(54,33.5),90,(21.95,69.9),270,'Direction bridge: blocks DC')
C4='Capacitor_SMD:C_0402_1005Metric'; R4='Resistor_SMD:R_0402_1005Metric'

def grid(c,r): return D(87+6*c,15+13*r)     # block 2
def cap(c,r): return D(49+7*c,56+14*r)      # block 3
# ---- line driver and echo-cancelling receiver ----
part('R37','Device:R','220R 1%',R4,{1:'LEDK',2:'GND'},grid(0,0),0,(22.6,51.6),180,'Transmit LED current')
part('R38','Device:R','330R',R4,{1:'RXE',2:'GND'},grid(1,0),0,(29.1,55),0,'Receive load')
part('C24','Device:C','100nF 16V',C4,{1:'RXE',2:'RXP'},grid(2,0),0,(27.1,55),180,'Audio coupling')
part('R9','Device:R','100k',R4,{1:'RXP',2:'VMID'},grid(3,0),0,(25.15,55),180,'Bias')
part('R11','Device:R','10k 1%',R4,{1:'RXN',2:'RXO'},grid(4,0),0,(25.15,53),0,'Receive gain')
part('R12','Device:R','2k 1%',R4,{1:'RXN',2:'RXG'},grid(5,0),0,(25.15,54),0,'Receive gain')
part('C26','Device:C','2.2uF 6.3V',C4,{1:'RXG',2:'GND'},grid(6,0),0,(27.1,54),0,'Receive gain')
part('R24','Device:R','10k',R4,{1:'VA',2:'VMID'},grid(11,1),0,(28.9,52),0,'Half supply')
part('R25','Device:R','10k',R4,{1:'VMID',2:'GND'},grid(12,1),0,(29.1,54),0,'Half supply')
part('C25','Device:C','4.7uF 6.3V',C4,{1:'VMID',2:'GND'},grid(13,1),0,(29.1,53),0,'Half supply')
part('U5','local:LMV358','LMV358','Package_SO:VSSOP-8_3.0x3.0mm_P0.65mm',{1:'LEDA',2:'DN',3:'DP',4:'GND',5:'RXP',6:'RXN',7:'RXO',8:'VA'},D(149,17),0,(20.6,53.84),0,'Dual rail-to-rail op-amp, 3.3 V','LMV358IDGK or equal (VSSOP-8)')
part('R35','Device:R','2.2k 1%',R4,{1:'DN',2:'LEDK'},grid(5,1),0,(23.1,49.65),0,'Line driver')
part('R36','Device:R','2.2k 1%',R4,{1:'DP',2:'VB'},grid(6,1),0,(23.1,50.65),0,'Line driver')
part('R22','Device:R','5.6k',R4,{1:'VA',2:'VB'},grid(7,1),0,(27.1,51),180,'LED bias')
part('R23','Device:R','1k',R4,{1:'VB',2:'GND'},grid(8,1),0,(25.15,50),0,'LED bias')
part('C22','Device:C','10uF 6.3V',C6,{1:'VB',2:'GND'},grid(9,1),0,(27.9,49.75),0,'LED bias')
part('C23','Device:C','100nF 16V',C4,{1:'VA',2:'GND'},grid(10,1),0,(25.15,52),0,'Op-amp supply')
# ---- line polarity: tells that the called person has answered ----
part('R50','Device:R','10k',R6,{1:'L_TIP_SW',2:'L_PA'},D(191,20),90,(38.6,66.2),0,'Polarity detector current')
part('D6','Device:D','1N4148WS','Diode_SMD:D_SOD-323',{1:'L_PB',2:'L_PA'},D(200,20),180,(38.6,68.4),0,'Polarity detector','1N4148WS (LCSC C2128)')
part('U10','local:Opto','EL357N-B','Package_SO:SO-4_4.4x3.6mm_P2.54mm',{1:'L_PB',2:'L_RING',3:'GND',4:'POL_DET'},D(214,21),0,(18.2,60),90,'Line polarity by light','EL357N(B)(TA)-G or LTV-357T-B')
# ---- listening to the line while the telephone is on the hook (caller number) ----
CY='local:C_2211_5728Metric'; R8='Resistor_SMD:R_0805_2012Metric'
def sn(c,r): return D(181+7*c,17+13*r)
part('C60','Device:C','220pF X1/Y2',CY,{1:'L_TIP_F',2:'CID_T'},D(16,130),90,(34.4,60),90,'Safety capacitor over the isolation gap','Murata GA352QR7GF221KW31L or FK21X221K502EEG (LCSC C7466501)')
part('C61','Device:C','220pF X1/Y2',CY,{1:'L_RING',2:'CID_R'},D(16,138),90,(41.8,60),90,'Safety capacitor over the isolation gap','Murata GA352QR7GF221KW31L or FK21X221K502EEG (LCSC C7466501)')
part('R60','Device:R','10k',R8,{1:'CID_T',2:'CID_N'},D(24,130),90,(34.4,54.7),90,'Surge current limit')
part('R61','Device:R','10k',R8,{1:'CID_R',2:'CID_P'},D(24,138),90,(41.8,54.7),90,'Surge current limit')
part('U15','Power_Protection:USBLC6-2SC6','USBLC6-2SC6','Package_TO_SOT_SMD:SOT-23-6',{1:'CID_N',2:'GND',3:'CID_P',4:'CID_P',5:'+3V3',6:'CID_N'},D(104,152),0,(38.1,54.75),0,'Input protection','ST USBLC6-2SC6 or equal')
part('U9','local:LMV358','LMV358','Package_SO:VSSOP-8_3.0x3.0mm_P0.65mm',{1:'CID_1',2:'CID_N',3:'CID_P',4:'GND',5:'VREF',6:'CID_2N',7:'CID_2',8:'+3V3'},D(70,140),0,(37.4,51.05),0,'Listening amplifier, always on','LMV358IDGK or equal (VSSOP-8)')
def cd(c,r): return D(125+7*c,46+13*r)
S2=lambda c:D(184+6.5*c,43.5)
SN={'R62':(70,130,90),'C62':(70,126,90),'R63':(40,143,0),'C63':(48,143,0),'C64':(84,138,90),'R64':(91,138,90),'R65':(82,146.5,0),'C65':(88,146.5,0),'R66':(100.5,140,90),'C66':(104,143,0),'R67':(30,143.5,0),'R68':(30,150.5,0),'C67':(37,150.5,0),'C106':(92,128,0)}
for ref,sym,val,a,b,pos,rot,ds in(('R62','R','100k 1%','CID_N','CID_1',(32.7,51.15),180,'First stage'),('C62','C','82pF C0G','CID_N','CID_1',(32.7,50.2),180,'First stage'),('R63','R','100k 1%','CID_P','VREF',(32.4,53.05),180,'First stage'),('C63','C','82pF C0G','CID_P','VREF',(32.7,52.1),180,'First stage'),
 ('C64','C','10nF 25V','CID_1','CID_A',(41.75,48.9),0,'High-pass'),('R64','R','15k 1%','CID_A','CID_2N',(43.65,48.9),0,'Second stage'),('R65','R','220k 1%','CID_2','CID_2N',(43.65,49.85),0,'Second stage'),('C65','C','82pF C0G','CID_2','CID_2N',(41.75,49.85),180,'Second stage'),
 ('R66','R','1k','CID_2','ADC_CID',(41.75,50.8),0,'Input filter'),('C66','C','4.7nF','ADC_CID','GND',(43.65,50.8),0,'Input filter'),('R67','R','47k','+3V3','VREF',(41.75,51.75),0,'Half supply'),('R68','R','47k','VREF','GND',(43.65,51.75),0,'Half supply'),('C67','C','1uF 6.3V','VREF','GND',(44.2,53.6),90,'Half supply'),('C106','C','100nF 16V','+3V3','GND',(40.6,48.2),90,'Amplifier supply')):
    x,y,q=SN[ref]; part(ref,'Device:'+sym,val,(R4 if sym=='R' else C4),{1:a,2:b},D(x,y),q,pos,rot,ds)

# ---- voice of all chips is added in U5A: one resistor network and one capacitor per chip ----
part('R21','Device:R','1k',R4,{1:'RXO',2:'RXF'},grid(7,0),0,(25.15,51.0),180,'Input filter')
VX={'A':(16.2,49.5),'B':(19.6,49.5),'C':(23.0,49.5),'D':(26.4,49.5)}
for k,(c,(x,y)) in enumerate(VX.items()):
    n={'A':'1','B':'21','C':'22','D':'23'}[c]
    part('RN'+n,'Device:R_Pack04','4x10k 1%','Resistor_SMD:R_Array_Convex_4x0402',{1:'DAP_'+c,2:'FP_'+c,3:'DAN_'+c,4:'FN_'+c,5:'DN',6:'FN_'+c,7:'DP',8:'FP_'+c},D(126+13*k,114),0,(x,y),0,'Adds the voice of chip '+c,'4D02WGF1002TCE or equal')
    part('CF'+n,'Device:C','330pF C0G',C4,{1:'FP_'+c,2:'FN_'+c},D(134+13*k,114),0,(x,y-1.75),0,'Output filter')
# ---- one radio site: chip, crystal, supply capacitors, antenna. Positions are those of Rev H, turned for each board edge ----
def site_a(x,y,r): return (x,y),r
def site_b(x,y,r): return (x+26,y),r
def site_c(x,y,r): return (y,CY0-x),(r+90)%360
def site_d(x,y,r): return (BW-y,DY0+x),(r+270)%360
BW,BH=46.0,82.0; ISO=(58.0,62.0); CY0=42.0; DY0=23.7
SITES={'A':('',site_a,8),'B':('2',site_b,64),'C':('3',site_c,120),'D':('4',site_d,176)}
SAT={'A':'1','B':'21','C':'22','D':'23'}
def site(c):
    s,f,ox=SITES[c]; A=c=='A'; X=lambda n:n+'_'+c
    def q(ref,sym,val,fp,nets,sx,sy,srot,x,y,r,desc='',mpn=''):
        p,rr=f(x,y,r); part(ref+s if not ref.startswith('U') else ref,sym,val,fp,nets,D(ox+sx,41+sy),srot,(round(p[0],2),round(p[1],2)),rr,desc+('' if desc=='' else f' (chip {c})'),mpn)
    n={1:X('VCOM'),2:X('DAP'),3:X('DAN'),10:'VBAT',11:X('BTAVDD'),16:X('RF_CHIP'),17:X('XI'),18:X('XO'),23:X('USB_DM'),24:X('USB_DP'),30:X('ADC'),31:X('+3V3') if not A else '+3V3',32:'GND',33:'GND'}
    n.update({6:'CID_IN',7:'SAT_RST',9:'LDO_IN',12:'USB_SEL0',14:'KEY',15:'USB_SEL1',19:'BUS_UP',20:'BUS_DOWN',22:'LED',25:'POL_DET',26:'HOOK',27:'RING_DET',28:'VA'} if A else {14:'SAT_RST',19:'BUS_DOWN',20:'BUS_UP'})
    if c in 'BD': n[21]=X('ID0')
    if c in 'CD': n[13]=X('ID1')
    V=n[31]
    q('U'+SAT[c],'local:AC6956C','AC6956C8','Package_DFN_QFN:QFN-32-1EP_4x4mm_P0.4mm_EP2.65x2.65mm_ThermalVias',n,20,22,0,14.05,15.15,180,'Bluetooth 5.1 audio chip, 240 MHz, 1 MB flash, holds up to 2 watches. No Wi-Fi','JieLi AC6956C8 (LCSC C6930510)')
    q('Y1','Device:Crystal_GND24','24MHz 12pF 10ppm','Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm',{1:X('XO'),2:'GND',3:X('XI'),4:'GND'},48,10,0,8.9,14.5,0,'Clock','YXC X322524MOB4SI (LCSC C70590)')
    for r,v,fp,net,sx,sy,x,y,ro,d in(('C14','10uF 10V',C8,'VBAT',5,52,17.35,8.85,90,'Chip supply'),('C30','1uF 10V',C4,'VBAT',12,52,16.35,11.5,90,'Chip supply'),('C32','1uF 6.3V',C4,X('BTAVDD'),19,52,15.3,11.5,90,'Radio supply 1.3 V'),('C31','4.7uF 6.3V',C4,V,26,52,16.0,18.4,0,'3.3 V made by the chip'),('C33','1uF 6.3V',C4,X('VCOM'),33,52,17.6,16.6,0,'Audio reference')):
        q(r,'Device:C',v,fp,{1:net,2:'GND'},sx,sy,0,x,y,ro,d)
    q('C7','Device:C','2.2uF 6.3V',C4,{1:'RXF',2:X('ADC')},40,52,0,15.6,19.4,180,'Voice input coupling'); q('C8','Device:C','1nF',C4,{1:X('ADC'),2:'GND'},47,52,0,15.6,20.36,0,'Radio noise filter')
    q('R30','Device:R','0R',R4,{1:X('RF_CHIP'),2:X('RF_ANT')},45,22,90,12.65,10.4,90,'Antenna choice: 0R here and R44 empty = printed antenna')
    q('R44','Device:R','NF',R4,{1:X('RF_CON'),2:X('RF_CHIP')},46.5,36,270,11.65,11.85,0,'Antenna choice: 0R here and R30 empty = antenna connector')
    q('J3','Connector:Conn_Coaxial','NF U.FL','Connector_Coaxial:U.FL_Hirose_U.FL-R-SMT-1_Vertical',{1:X('RF_CON'),2:'GND'},36.5,36,0,8.7,10.3,180,'Place for an external antenna connector (U.FL / IPEX 1)','Hirose U.FL-R-SMT-1(10) (LCSC C88373)')
    q('C44','Device:C','NF',C4,{1:X('RF_CHIP'),2:'GND'},37,28,0,13.75,11.83,0,'Antenna tuning'); q('C45','Device:C','NF',C4,{1:X('RF_ANT'),2:'GND'},50,31,0,13.75,8.95,0,'Antenna tuning')
    q('AE1','local:Antenna_IFA','PCB antenna','RF_Antenna:Texas_SWRA117D_2.4GHz_Left',{1:X('RF_ANT'),2:'GND'},47,43.5,0,12.65,6.75,0,'Printed on the board (TI SWRA117D)')
    for k,(i,sx) in enumerate((('ID0',40),('ID1',47))):
        if X(i) in n.values(): q('R5'+str(k+4),'Device:R','1k',R4,{1:X(i),2:'GND'},(12,19)[k],60.5,0,(18.6,10.3)[0] if k==0 else 18.6,(13.6,14.7)[k],0,'Chip number')
for c in SITES: site(c)
# ---- signals between the chips ----
part('R55','Device:R','10k',R4,{1:'+3V3',2:'BUS_UP'},D(182,113),0,(23.0,30.0),90,'Bus rests high')
part('R56','Device:R','100k',R4,{1:'USB_SEL0',2:'GND'},D(190,113),0,(13.2,46.2),0,'USB rests on chip A')
part('R57','Device:R','100k',R4,{1:'USB_SEL1',2:'GND'},D(198,113),0,(13.2,47.2),0,'USB rests on chip A')
part('C50','Device:C','1uF 10V',C4,{1:'CID_IN',2:'ADC_CID'},D(206,113),0,(31.5,48.4),0,'Coupling of the listening amplifier')
# ---- USB socket and switch ----
part('J2','Connector:USB_C_Receptacle_USB2.0_16P','USB-C','Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12',{**{k:'GND' for k in('A1','A12','B1','B12','S1')},**{k:'+5V' for k in('A4','A9','B4','B9')},'A5':'CC1','B5':'CC2','A6':'USB_DP','B6':'USB_DP','A7':'USB_DM','B7':'USB_DM'},D(122,142),0,(3.8,49.4),270,'5 V power and flashing','TYPE-C-31-M-12 (LCSC C165948)')
part('R17','Device:R','5.1k',R4,{1:'CC1',2:'GND'},D(140,130),0,(10.6,52.0),0,'USB-C sink')
part('R18','Device:R','5.1k',R4,{1:'CC2',2:'GND'},D(148,130),0,(10.6,46.9),0,'USB-C sink')
part('U25','Power_Protection:USBLC6-2SC6','USBLC6-2SC6','Package_TO_SOT_SMD:SOT-23-6',{1:'USB_DM',2:'GND',3:'USB_DP',4:'USB_DP',5:'+5V',6:'USB_DM'},D(146,150),0,(10.8,49.4),0,'USB protection','USBLC6-2SC6 (LCSC C2827654)')
part('U24','local:HCT4052','74HCT4052PW','Package_SO:TSSOP-16_4.4x5mm_P0.65mm',{1:'USB_DM_A',2:'USB_DM_C',3:'USB_DM',4:'USB_DM_D',5:'USB_DM_B',6:'GND',7:'GND',8:'GND',9:'USB_SEL1',10:'USB_SEL0',11:'USB_DP_D',12:'USB_DP_A',13:'USB_DP',14:'USB_DP_B',15:'USB_DP_C',16:'+5V'},D(169,144),0,(16.6,44.6),0,'Connects the USB socket to one of the chips','Nexperia 74HCT4052PW (TSSOP-16)')
part('C49','Device:C','100nF 16V',C4,{1:'+5V',2:'GND'},D(156,130),0,(21.2,45.0),0,'Switch supply')
part('R42','Device:R','1R',R6,{1:'+5V',2:'LDO_IN'},D(164,130),0,(8.6,43.6),180,'Stops voltage peaks when USB is plugged in')
part('C47','Device:C','10uF 10V',C6,{1:'LDO_IN',2:'GND'},D(172,130),0,(8.6,42.4),180,'Charger input')
# ---- battery, button, light: as in Rev H ----
part('BT1','Device:Battery_Cell','3.7V Li-ion','Connector_JST:JST_PH_B2B-PH-K_1x02_P2.00mm_Vertical',{1:'VBAT',2:'BAT_N'},D(20,114),0,(2.3,15.7),0,'Battery socket; battery: 3.7 V lithium, 500 to 1200 mAh','JST B2B-PH-K-S (2.0 mm)')
part('U8','local:XB5353A','XB5353A','Package_TO_SOT_SMD:SOT-23-5',{2:'BAT_N',3:'BAT_V',4:'GND',5:'GND'},D(42,114),0,(9.0,18.6),0,'Battery protection: over-charge, over-discharge, short circuit, reversed battery','XySemi XB5353A (LCSC C80628)')
part('R43','Device:R','100R',R4,{1:'VBAT',2:'BAT_V'},D(62,114),0,(8.55,21.8),0,'Protection chip supply')
part('C46','Device:C','100nF 16V',C4,{1:'BAT_V',2:'BAT_N'},D(71,114),0,(8.55,20.85),0,'Protection chip supply')
part('R19','Device:R','1k',R4,{1:'LED',2:'LED_A'},D(86,114),0,(4.4,12.65),180,'LED current')
part('D4','Device:LED','GREEN','LED_SMD:LED_0603_1608Metric',{1:'GND',2:'LED_A'},D(94,114),90,(3.2,11.35),0,'Status LED')
part('SW1','Switch:SW_Push','BUTTON','Button_Switch_SMD:SW_SPST_B3U-1000P',{1:'KEY',2:'GND'},D(108,114),0,(3.2,8.9),180,'Answer / hang up; pairing; hold while USB is plugged in = flash mode','B3U-1000P or equal')
part('R2','Device:R','47k',R6,{1:'+3V3',2:'RING_DET'},D(214,113),0,(12.6,54.86),0,'Ring pull-up')
part('R51','Device:R','47k',R4,{1:'+3V3',2:'POL_DET'},D(222,15),0,(15.6,54.4),0,'Polarity pull-up')
part('R3','Device:R','330R',R6,{1:'HOOK',2:'HOOK_A'},D(222,113),0,(8.4,54.6),0,'Hook LED current')
# explicit schematic wires in the line block (grid units); everything else uses labels
WIRES=[[(10,9),(11,9),(11,6),(12,6)],[(15,6),(32,6),(32,2),(31,2)],[(10,10),(11,10),(11,20),(36,20),(36,15)],
[(17,6),(17,11.5)],[(17,14.5),(17,20)],[(20,6),(20,7)],[(20,10),(20,11)],[(20,14),(20,15),(21,15)],[(21,17),(20,17),(20,20)],
[(31,4),(36,4),(36,9)],[(39,12),(40,12),(40,8),(52,8),(60,8),(60,9)],[(33,12),(32,12),(32,22),(61,22),(61,16)],
[(42,8),(42,13.5)],[(42,16.5),(42,22)],[(46,8),(46,9)],[(46,12),(46,15)],[(46,18),(46,22)],[(44,15),(46,15)],[(44,18),(44,22)],[(46,14),(48,14)],
[(51,12),(51,8)],[(51,16),(51,17)],[(51,20),(51,22)],[(54,8),(54,9.5)],[(54,12.5),(54,13.5)],[(54,16.5),(54,22)],[(60,12),(60,14),(61,14)]]
NETLBL={'L_TIP':(11,6),'L_TIP_F':(22,6),'L_RING':(13,20),'L_TIP_SW':(33,4),'L_LP':(48,8),'L_LN':(48,22),'L_GB':(46,13),'L_GE':(51,16.5),'L_Z':(54,13),'L_RXA':(60,13),'L_RD1':(20,10.5),'L_RD2':(20,14.5)}
# wires of the new blocks, in sheet grid units
WIRES2=[[(192.5,20),(198.5,20)],[(201.5,20),(211,20)],[(217,20),(226,20)],[(222,16.5),(222,20)],
 [(17.5,130),(22.5,130)],[(17.5,138),(22.5,138)],[(25.5,130),(62,130),(68.5,130)],[(62,126),(62,130),(62,139),(66,139)],[(62,126),(68.5,126)],[(71.5,130),(78,130)],[(71.5,126),(78,126),(78,138)],[(74,138),(82.5,138)],
 [(25.5,138),(66,138)],[(40,138),(40,141.5)],[(48,138),(48,141.5)],[(40,144.5),(40,147)],[(48,144.5),(48,147)],[(30,147),(60,147),(60,141),(66,141)],[(30,145),(30,149)],[(37,147),(37,149)],
 [(85.5,138),(89.5,138)],[(92.5,138),(96,138),(96,150),(63,150),(63,142),(66,142)],[(82,148),(82,150)],[(88,148),(88,150)],[(74,140),(99,140)],[(82,140),(82,145)],[(88,140),(88,145)],[(102,140),(106,140)],[(104,140),(104,141.5)]]
NETLBL2={'L_PA':(194,20),'L_PB':(204,20),'POL_DET':(226,20),'CID_T':(18.5,130),'CID_R':(18.5,138),'CID_N':(50,130),'CID_P':(52,138),'CID_1':(78,134),'VREF':(42,147),'CID_A':(86.5,138),'CID_2N':(70,150),'CID_2':(90,140),'ADC_CID':(106,140)}

CHIPS=('U1','U21','U22','U23')
def box_of(f,x1,y1,x2,y2):
    a=[f(x,y,0)[0] for x,y in((x1,y1),(x2,y1),(x2,y2),(x1,y2))]; return (min(p[0] for p in a),min(p[1] for p in a),max(p[0] for p in a),max(p[1] for p in a))
SX={'A':(0,22.99),'B':(-3.01,20),'C':(-2.4,18.4),'D':(-2.4,18.4)}      # width of the area without ground at each antenna, in site coordinates
ANTS=[box_of(SITES[c][1],SX[c][0],0,SX[c][1],6.45) for c in SITES]      # antenna areas: no other copper
NOGND=[box_of(SITES[c][1],SX[c][0],0,SX[c][1],7.22) for c in SITES]
J3KEEPS=[box_of(SITES[c][1],7.15,9.4,9.15,11.2) for c in SITES]
NOBOT=[box_of(SITES[c][1],11.6,7.2,13.7,12.9) for c in SITES]      # ground stays closed under the antenna lines
NOTOP=J3KEEPS+[box_of(SITES[c][1],*r) for c in SITES for r in((12.0,9.3,13.3,11.6),(10.9,11.3,12.5,12.4))]
PREFIX='RF_'                                  # antenna nets: routed by hand
WIDE=('+5V','LDO_IN','VBAT','BAT_N')          # routed 0.35 mm wide
PLANE={'GND':1}
HAND={(p['ref'],'1') for p in P if p['desc'].startswith('Chip supply')}|{(u,'10') for u in CHIPS}|{(p['ref'],'1') for p in P if p['desc'].startswith('Radio supply')}|{(u,'11') for u in CHIPS}      # joined by hand in gen_pcb.py
# small parts moved by legalize.py so that no courtyards overlap
NUDGE={}
for p in P:
    if p['ref'] in NUDGE: p['pcb']=NUDGE[p['ref']]
