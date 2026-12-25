"""Single source of truth: every part, its pins->nets, schematic position and PCB position."""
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
part('J1','Connector:6P4C','RJ11 6P4C','Connector_RJ:RJ14_Connfly_DS1133-S4_Horizontal',{2:'L_RING',3:'L_TIP'},g(6,10),0,(9.6,42.2),180,'Phone line socket, centre pair used','DS1133-S4 or equal')
part('RT1','Device:Polyfuse','250V 120mA PTC','local:PTC_Radial_P5.08mm',{1:'L_TIP',2:'L_TIP_F'},g(13.5,6),90,(27.6,36.3),0,'Telecom resettable fuse, 250 V','TRF250-120 or equal')
part('D1','Device:D_TVS','P3100SB','Diode_SMD:D_SMB',{1:'L_RING',2:'L_TIP_F'},g(17,13),90,(18.6,37.4),90,'Thyristor surge protector, 275 V standoff','P3100SB or equal')
part('C1','Device:C','100nF 250V X7R',C12,{1:'L_TIP_F',2:'L_RD1'},g(20,8.5),0,(7.5,35.05),180,'Ring coupling')
part('R1','Device:R','22k',R12,{1:'L_RD1',2:'L_RD2'},g(20,12.5),0,(2.9,35.05),180,'Ring current limit')
part('U4','Isolator:LTV-354T','LTV-354T','Package_SO:SO-4_4.4x3.6mm_P2.54mm',{1:'L_RD2',2:'L_RING',3:'GND',4:'RING_DET'},g(24,16),0,(12.0,29.0),90,'AC-input optocoupler, ring detect','LTV-354T / EL354N')
part('K1','local:PhotoMOS','AQY214S','Package_SO:SO-4_4.4x4.3mm_P2.54mm',{1:'HOOK_A',2:'GND',3:'L_TIP_SW',4:'L_TIP_F'},g(28,3),0,(4.8,29.0),270,'PhotoMOS 400 V, hook switch','AQY214S / APY214S / GAQY214S')
part('BR1','Diode_Bridge:MB6S','MB6S','Package_TO_SOT_SMD:TO-269AA',{1:'L_RING',2:'L_TIP_SW',3:'L_LP',4:'L_LN'},g(36,12),0,(26.9,41.6),0,'Bridge 600 V','MB6S')
part('D2','Device:D_Zener','SMF18A','Diode_SMD:D_SOD-123F',{1:'L_LP',2:'L_LN'},g(42,15),270,(22.45,45.7),0,'Clamp during hook transition','SMF18A (SOD-123FL)')
part('R4','Device:R','4.7k',R6,{1:'L_LP',2:'L_GB'},g(46,10.5),0,(17.6,45.3),0,'Gyrator bias')
part('R5','Device:R','3.3k',R6,{1:'L_GB',2:'L_LN'},g(46,16.5),0,(17.6,47.0),0,'Gyrator bias')
part('C4','Device:C','22uF 25V',C12,{1:'L_GB',2:'L_LN'},g(44,16.5),0,(18.4,43.0),0,'Gyrator filter')
part('Q1','Device:Q_NPN_BCE','BCX56','Package_TO_SOT_SMD:SOT-89-3',{1:'L_GB',2:'L_LP',3:'L_GE'},g(50,14),0,(28.6,47.2),0,'Holds DC loop current','BCX56 (SOT-89)')
part('R6','Device:R','22R 1/4W',R12,{1:'L_GE',2:'L_LN'},g(51,18.5),0,(22.2,48.1),0,'Gyrator emitter')
part('C5','Device:C','10uF 25V',C12,{1:'L_LP',2:'L_Z'},g(54,11),0,(12.2,35.05),0,'DC block for line termination')
part('R40','Device:R','820R',R6,{1:'L_Z',2:'L_LN'},g(54,15),0,(17.6,48.7),0,'Line termination')
part('R41','Device:R','3.3k',R6,{1:'L_LP',2:'L_RXA'},g(60,10.5),0,(21.2,50.1),0,'Receive optocoupler current')
part('U7','local:Opto','EL357N-B','Package_SO:SO-4_4.4x3.6mm_P2.54mm',{1:'L_RXA',2:'L_LN',3:'RXE',4:'+3V3'},g(64,15),0,(29.2,29.0),90,'Voice line to chip, by light','EL357N(B)(TA)-G or LTV-357T-B')
part('U6','local:Opto','EL357N-B','Package_SO:SO-4_4.4x3.6mm_P2.54mm',{1:'LEDA',2:'LEDK',3:'L_LN',4:'L_LP'},D(156,17),0,(24.5,29.0),270,'Voice chip to line, by light','EL357N(B)(TA)-G or LTV-357T-B')
C4='Capacitor_SMD:C_0402_1005Metric'; R4='Resistor_SMD:R_0402_1005Metric'

def grid(c,r): return D(76+6*c,15+13*r)     # block 2
def cap(c,r): return D(47+6*c,54+12*r)      # block 3
# ---- line driver and echo-cancelling receiver ----
part('R37','Device:R','220R 1%',R4,{1:'LEDK',2:'GND'},grid(0,0),0,(23.4,22.0),0,'Transmit LED current')
part('R38','Device:R','330R',R4,{1:'RXE',2:'GND'},grid(1,0),0,(27.4,24.0),0,'Receive load')
part('C24','Device:C','100nF 16V',C4,{1:'RXE',2:'RXP'},grid(2,0),0,(25.4,24.0),180,'Audio coupling')
part('R9','Device:R','100k',R4,{1:'RXP',2:'VMID'},grid(3,0),0,(23.4,24.0),180,'Bias')
part('R11','Device:R','10k 1%',R4,{1:'RXN',2:'RXO'},grid(4,0),0,(18.35,17.0),0,'Receive gain')
part('R12','Device:R','2k 1%',R4,{1:'RXN',2:'RXG'},grid(5,0),0,(23.4,23.0),0,'Receive gain')
part('C26','Device:C','2.2uF 6.3V',C4,{1:'RXG',2:'GND'},grid(6,0),0,(25.4,23.0),0,'Receive gain')
part('R24','Device:R','10k',R4,{1:'+3V3',2:'VMID'},grid(11,1),0,(20.35,16.1),0,'Half supply')
part('R25','Device:R','10k',R4,{1:'VMID',2:'GND'},grid(12,1),0,(27.4,23.0),0,'Half supply')
part('C25','Device:C','4.7uF 6.3V',C4,{1:'VMID',2:'GND'},grid(13,1),0,(25.4,22.0),0,'Half supply')
part('R21','Device:R','1k',R4,{1:'RXO',2:'RXF'},grid(7,0),0,(18.35,16.0),180,'Input filter')
part('C7','Device:C','2.2uF 6.3V',C4,{1:'RXF',2:'ADCP'},grid(8,0),0,(16.1,13.9),180,'Audio input coupling')
part('C8','Device:C','1nF',C4,{1:'ADCP',2:'GND'},grid(9,0),0,(16.1,14.9),0,'Radio noise filter')
part('U5','local:LMV358','LMV358','Package_SO:VSSOP-8_3.0x3.0mm_P0.65mm',{1:'LEDA',2:'DN',3:'DP',4:'GND',5:'RXP',6:'RXN',7:'RXO',8:'+3V3'},D(141,17),0,(18.7,23.5),0,'Dual rail-to-rail op-amp, 3.3 V','LMV358IDGK or equal (VSSOP-8)')
part('R31','Device:R','1k',R4,{1:'DACN',2:'FN'},grid(0,1),0,(16.1,19.9),0,'Output filter')
part('R32','Device:R','1k',R4,{1:'DACP',2:'FP'},grid(1,1),0,(16.1,18.9),0,'Output filter')
part('C21','Device:C','1.5nF',C4,{1:'FP',2:'FN'},grid(2,1),0,(17.9,19.4),270,'Output filter')
part('R33','Device:R','10k 1%',R4,{1:'FN',2:'DN'},grid(3,1),0,(19.7,19.9),0,'Line driver')
part('R34','Device:R','10k 1%',R4,{1:'FP',2:'DP'},grid(4,1),0,(19.7,18.9),0,'Line driver')
part('R35','Device:R','2.2k 1%',R4,{1:'DN',2:'LEDK'},grid(5,1),0,(21.6,19.9),0,'Line driver')
part('R36','Device:R','2.2k 1%',R4,{1:'DP',2:'VB'},grid(6,1),0,(21.6,18.9),0,'Line driver')
part('R22','Device:R','5.6k',R4,{1:'+3V3',2:'VB'},grid(7,1),0,(20.35,14.1),0,'Half supply')
part('R23','Device:R','1k',R4,{1:'VB',2:'GND'},grid(8,1),0,(20.35,15.1),0,'LED bias')
part('C22','Device:C','10uF 6.3V',C6,{1:'VB',2:'GND'},grid(9,1),0,(22.1,15.9),90,'Half supply')
part('C23','Device:C','100nF 16V',C4,{1:'+3V3',2:'GND'},grid(10,1),0,(21.45,21.1),0,'Op-amp supply')
# ---- Bluetooth chip ----
part('U1','local:SF32LB52BU36','SF32LB52BU36','local:SF32LB52_QFN68',{**{n:'+3V3' for n in(19,14,21,23,38,52,20)},69:'GND',18:'BUCK_LX',17:'BUCK_FB',16:'VOUT1',15:'VOUT2',13:'VRET',12:'VRTC',39:'AVREF',40:'MICBIAS',68:'GVREF',41:'ADCP',37:'DACP',36:'DACN',53:'RF_CHIP',55:'XI',54:'XO',29:'RING_DET',25:'HOOK',46:'LED',47:'BTN',27:'RXD',26:'TXD',50:'CAL',66:'RST'},D(27,70),0,(10.2,16.2),0,'Bluetooth 5.3 Classic+LE chip, ARM Cortex-M33, audio, 1 MB flash. No Wi-Fi','SiFli SF32LB52BU36')
part('Y1','Device:Crystal_GND24','48MHz 8.8pF 10ppm','Crystal:Crystal_SMD_2016-4Pin_2.0x1.6mm',{1:'XI',2:'GND',3:'XO',4:'GND'},cap(0,0),0,(9.6,10.0),180,'Main crystal, 2016 size','E1SB48E001G00E / SX20Y048000B31T-8.8')
part('L1','Device:L','4.7uH 0.5A','Inductor_SMD:L_1008_2520Metric',{1:'BUCK_LX',2:'BUCK_FB'},cap(1,0),0,(5.2,22.2),180,'Chip buck converter, DCR max 0.4 ohm','4.7uH 2520, Isat min 450 mA')
part('C31','Device:C','4.7uF 6.3V',C4,{1:'BUCK_FB',2:'GND'},cap(2,0),0,(4.6,20.15),180,'')
part('C32','Device:C','4.7uF 6.3V',C4,{1:'VOUT1',2:'GND'},cap(3,0),0,(4.6,19.15),180,'')
part('C33','Device:C','4.7uF 6.3V',C4,{1:'VOUT2',2:'GND'},cap(4,0),0,(4.6,18.15),180,'')
part('C34','Device:C','4.7uF 6.3V',C4,{1:'+3V3',2:'GND'},cap(5,0),0,(4.6,17.15),180,'')
part('C35','Device:C','470nF 6.3V',C4,{1:'VRET',2:'GND'},cap(6,0),0,(4.6,16.15),180,'')
part('C36','Device:C','1uF 6.3V',C4,{1:'VRTC',2:'GND'},cap(7,0),0,(4.6,15.15),180,'')
part('C30','Device:C','10uF 6.3V',C6,{1:'+3V3',2:'GND'},cap(8,0),0,(7.9,21.7),270,'')
part('C37','Device:C','1uF 6.3V',C4,{1:'+3V3',2:'GND'},cap(9,0),0,(9.13,22.6),270,'')
part('C38','Device:C','2.2uF 6.3V',C4,{1:'+3V3',2:'GND'},cap(10,0),0,(10.09,22.6),270,'')
part('C39','Device:C','2.2uF 6.3V',C4,{1:'+3V3',2:'GND'},cap(0,1),0,(16.1,17.9),0,'')
part('C40','Device:C','1uF 6.3V',C4,{1:'AVREF',2:'GND'},cap(1,1),0,(16.1,16.9),0,'')
part('C41','Device:C','1uF 6.3V',C4,{1:'MICBIAS',2:'GND'},cap(2,1),0,(16.1,15.9),0,'')
part('C42','Device:C','4.7uF 6.3V',C4,{1:'+3V3',2:'GND'},cap(3,1),0,(15.6,12.55),0,'')
part('C43','Device:C','4.7uF 6.3V',C4,{1:'GVREF',2:'GND'},cap(4,1),0,(6.4,11.6),180,'')
part('R30','Device:R','0R',R4,{1:'RF_CHIP',2:'RF_ANT'},cap(5,1),0,(12.65,10.4),90,'Antenna tuning, series')
part('C44','Device:C','NF',C4,{1:'RF_CHIP',2:'GND'},cap(6,1),0,(13.75,11.83),0,'Antenna tuning, normally empty')
part('C45','Device:C','NF',C4,{1:'RF_ANT',2:'GND'},cap(7,1),0,(13.75,8.95),0,'Antenna tuning, normally empty')
part('AE1','local:Antenna_IFA','PCB antenna','RF_Antenna:Texas_SWRA117D_2.4GHz_Left',{1:'RF_ANT',2:'GND'},D(97,68),0,(12.65,6.75),0,'Printed on the board (TI SWRA117D)')
part('R2','Device:R','47k',R6,{1:'+3V3',2:'RING_DET'},cap(0,2),0,(12.6,23.86),0,'Ring pull-up')
part('R3','Device:R','330R',R6,{1:'HOOK',2:'HOOK_A'},cap(1,2),0,(4.8,24.35),0,'Hook LED current')
part('R19','Device:R','1k',R6,{1:'LED',2:'LED_A'},cap(2,2),0,(29.9,21.9),0,'LED current')
part('D4','Device:LED','GREEN','LED_SMD:LED_0603_1608Metric',{1:'GND',2:'LED_A'},cap(3,2),90,(29.9,20.3),0,'Status LED')
part('SW1','Switch:SW_Push','BUTTON','Button_Switch_SMD:SW_SPST_B3U-1000P',{1:'BTN',2:'GND'},cap(4.5,2),0,(26.0,19.85),0,'Answer / hang up; hold 3 s to pair','B3U-1000P or equal')
# ---- power ----
part('U3','Regulator_Linear:AP2112K-3.3','AP2112K-3.3','Package_TO_SOT_SMD:SOT-23-5',{1:'+5V',2:'GND',3:'+5V',5:'+3V3'},D(148,50),0,(18.9,9.3),180,'3.3 V LDO','ME6211C33M5G or AP2112K-3.3')
part('J2','Connector:USB_C_Receptacle_USB2.0_16P','USB-C 5V','Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12',{**{k:'GND' for k in('A1','A12','B1','B12','S1')},**{k:'+5V' for k in('A4','A9','B4','B9')},'A5':'CC1','B5':'CC2'},D(126,60),0,(28.2,8.6),90,'Power input','TYPE-C-31-M-12')
part('J3','Connector_Generic:Conn_01x06','PROG','Connector_PinHeader_1.27mm:PinHeader_1x06_P1.27mm_Vertical',{1:'+3V3',2:'GND',3:'RXD',4:'TXD',5:'RST',6:'CAL'},D(150,86),0,(24.4,15.9),90,'Programming pads (leave empty)')
part('C14','Device:C','10uF 10V',C8,{1:'+5V',2:'GND'},D(138,72),0,(21.95,9.2),90,'LDO input')
part('C15','Device:C','10uF 10V',C8,{1:'+3V3',2:'GND'},D(144,72),0,(18.3,12.0),180,'LDO output')
part('R17','Device:R','5.1k',R4,{1:'CC1',2:'GND'},D(150,72),0,(21.9,12.1),180,'USB-C sink')
part('R18','Device:R','5.1k',R4,{1:'CC2',2:'GND'},D(156,72),0,(21.9,13.1),180,'USB-C sink')
# explicit schematic wires in the line block (grid units); everything else uses labels
WIRES=[[(10,9),(11,9),(11,6),(12,6)],[(15,6),(32,6),(32,2),(31,2)],[(10,10),(11,10),(11,20),(36,20),(36,15)],
[(17,6),(17,11.5)],[(17,14.5),(17,20)],[(20,6),(20,7)],[(20,10),(20,11)],[(20,14),(20,15),(21,15)],[(21,17),(20,17),(20,20)],
[(31,4),(36,4),(36,9)],[(39,12),(40,12),(40,8),(52,8),(60,8),(60,9)],[(33,12),(32,12),(32,22),(61,22),(61,16)],
[(42,8),(42,13.5)],[(42,16.5),(42,22)],[(46,8),(46,9)],[(46,12),(46,15)],[(46,18),(46,22)],[(44,15),(46,15)],[(44,18),(44,22)],[(46,14),(48,14)],
[(51,12),(51,8)],[(51,16),(51,17)],[(51,20),(51,22)],[(54,8),(54,9.5)],[(54,12.5),(54,13.5)],[(54,16.5),(54,22)],[(60,12),(60,14),(61,14)]]
NETLBL={'L_TIP':(11,6),'L_TIP_F':(22,6),'L_RING':(13,20),'L_TIP_SW':(33,4),'L_LP':(48,8),'L_LN':(48,22),'L_GB':(46,13),'L_GE':(51,16.5),'L_Z':(54,13),'L_RXA':(60,13),'L_RD1':(20,10.5),'L_RD2':(20,14.5)}
BW,BH=32.0,51.0; ISO=(27.0,31.0)

ANT=(0,0,22.6,6.45)   # antenna area: no other copper
GNDPOLY=[(.3,7.22),(22.9,7.22),(22.9,3.0),(BW-.3,3.0),(BW-.3,ISO[0]-.4),(.3,ISO[0]-.4)]
PRE=('RF_CHIP','RF_ANT')   # routed by hand in gen_pcb.py
