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
part('J1','Connector:6P4C','RJ11 6P4C','Connector_RJ:RJ14_Connfly_DS1133-S4_Horizontal',{2:'L_RING',3:'L_TIP'},g(6,10),0,(9.6,38.2),180,'Phone line socket, centre pair used','DS1133-S4 or equal')
part('RT1','Device:Polyfuse','250V 120mA PTC','local:PTC_Radial_P5.08mm',{1:'L_TIP',2:'L_TIP_F'},g(13.5,6),90,(27.6,32.3),0,'Telecom resettable fuse, 250 V','TRF250-120 or equal')
part('D1','Device:D_TVS','P3100SC','Diode_SMD:D_SMB',{1:'L_RING',2:'L_TIP_F'},g(17,13),90,(18.6,33.4),90,'Thyristor surge protector, 275 V standoff','Littelfuse P3100SCLRP (P3100SB is obsolete)')
part('C1','Device:C','100nF 250V X7R',C12,{1:'L_TIP_F',2:'L_RD1'},g(20,8.5),0,(7.5,31.05),180,'Ring coupling')
part('R1','Device:R','22k',R12,{1:'L_RD1',2:'L_RD2'},g(20,12.5),0,(2.9,31.05),180,'Ring current limit')
part('U4','Isolator:LTV-354T','LTV-354T','Package_SO:SO-4_4.4x3.6mm_P2.54mm',{1:'L_RD2',2:'L_RING',3:'GND',4:'RING_DET'},g(24,16),0,(12.0,25),90,'AC-input optocoupler, ring detect','LTV-354T / EL354N')
part('K1','local:PhotoMOS','AQY214S','Package_SO:SO-4_4.4x4.3mm_P2.54mm',{1:'HOOK_A',2:'GND',3:'L_TIP_SW',4:'L_TIP_F'},g(28,3),0,(4.8,25),270,'PhotoMOS 400 V, hook switch','AQY214S / APY214S / GAQY214S')
part('BR1','Diode_Bridge:MB6S','MB6S','Package_TO_SOT_SMD:TO-269AA',{1:'L_RING',2:'L_TIP_SW',3:'L_LP',4:'L_LN'},g(36,12),0,(26.9,37.6),0,'Bridge 600 V','MB6S')
part('D2','Device:D_Zener','SMF18A','Diode_SMD:D_SOD-123F',{1:'L_LP',2:'L_LN'},g(42,15),270,(22.45,41.7),0,'Clamp during hook transition','SMF18A (SOD-123FL)')
part('R4','Device:R','4.7k',R6,{1:'L_LP',2:'L_GB'},g(46,10.5),0,(17.6,41.3),0,'Gyrator bias')
part('R5','Device:R','3.3k',R6,{1:'L_GB',2:'L_LN'},g(46,16.5),0,(17.6,43),0,'Gyrator bias')
part('C4','Device:C','22uF 25V',C12,{1:'L_GB',2:'L_LN'},g(44,16.5),0,(18.4,39),0,'Gyrator filter')
part('Q1','Device:Q_NPN_BCE','BCX56','Package_TO_SOT_SMD:SOT-89-3',{1:'L_GB',2:'L_LP',3:'L_GE'},g(50,14),0,(28.6,43.2),0,'Holds DC loop current','BCX56 (SOT-89)')
part('R6','Device:R','22R 1/4W',R12,{1:'L_GE',2:'L_LN'},g(51,18.5),0,(22.2,44.1),0,'Gyrator emitter')
part('C5','Device:C','10uF 25V',C12,{1:'L_LP',2:'L_Z'},g(54,11),0,(12.2,31.05),0,'DC block for line termination')
part('R40','Device:R','820R 1%',R6,{1:'L_Z',2:'L_LN'},g(54,15),0,(17.6,44.7),0,'Line termination')
part('R41','Device:R','3.3k 1%',R6,{1:'L_LP',2:'L_RXA'},g(60,10.5),0,(21.2,46.1),0,'Receive optocoupler current')
part('U7','local:Opto','EL357N-B','Package_SO:SO-4_4.4x3.6mm_P2.54mm',{1:'L_RXA',2:'L_LN',3:'RXE',4:'+3V3'},g(64,15),0,(29.2,25),90,'Voice line to chip, by light','EL357N(B)(TA)-G or LTV-357T-B')
part('U6','local:Opto','EL357N-B','Package_SO:SO-4_4.4x3.6mm_P2.54mm',{1:'LEDA',2:'LEDK',3:'L_TXE',4:'L_LP'},D(156,17),0,(24.5,25),270,'Voice chip to line, by light','EL357N(B)(TA)-G or LTV-357T-B')
# bridge circuit that separates the two directions: R45 measures our own voice current, R46 + C48 subtract it at the LED of U7
part('R45','Device:R','100R 1%',R6,{1:'L_TXE',2:'L_LN'},D(22,33.5),90,(21.7,28.9),270,'Direction bridge: measures the voice we send')
part('R46','Device:R','1k 1%',R6,{1:'L_TXE',2:'L_HY'},D(38,33.5),90,(22.15,31.9),270,'Direction bridge: subtracts it at U7')
part('C48','Device:C','10uF 10V',C6,{1:'L_HY',2:'L_RXA'},D(54,33.5),90,(21.95,34.9),270,'Direction bridge: blocks DC')
C4='Capacitor_SMD:C_0402_1005Metric'; R4='Resistor_SMD:R_0402_1005Metric'

def grid(c,r): return D(76+6*c,15+13*r)     # block 2
def cap(c,r): return D(49+7*c,56+14*r)      # block 3
# ---- line driver and echo-cancelling receiver ----
part('R37','Device:R','220R 1%',R4,{1:'LEDK',2:'GND'},grid(0,0),0,(22.6,16.6),180,'Transmit LED current')
part('R38','Device:R','330R',R4,{1:'RXE',2:'GND'},grid(1,0),0,(29.1, 20.0),0,'Receive load')
part('C24','Device:C','100nF 16V',C4,{1:'RXE',2:'RXP'},grid(2,0),0,(27.1, 20.0),180,'Audio coupling')
part('R9','Device:R','100k',R4,{1:'RXP',2:'VMID'},grid(3,0),0,(25.15,20.0),180,'Bias')
part('R11','Device:R','10k 1%',R4,{1:'RXN',2:'RXO'},grid(4,0),0,(25.15,18.0),0,'Receive gain')
part('R12','Device:R','2k 1%',R4,{1:'RXN',2:'RXG'},grid(5,0),0,(25.15,19.0),0,'Receive gain')
part('C26','Device:C','2.2uF 6.3V',C4,{1:'RXG',2:'GND'},grid(6,0),0,(27.1, 19.0),0,'Receive gain')
part('R24','Device:R','10k',R4,{1:'VA',2:'VMID'},grid(11,1),0,(28.9,17.0),0,'Half supply')
part('R25','Device:R','10k',R4,{1:'VMID',2:'GND'},grid(12,1),0,(29.1, 19.0),0,'Half supply')
part('C25','Device:C','4.7uF 6.3V',C4,{1:'VMID',2:'GND'},grid(13,1),0,(29.1, 18.0),0,'Half supply')
part('R21','Device:R','1k',R4,{1:'RXO',2:'RXF'},grid(7,0),0,(25.15,16.0),180,'Input filter')
part('C7','Device:C','2.2uF 6.3V',C4,{1:'RXF',2:'ADCP'},grid(8,0),0,(15.6,19.4),180,'Audio input coupling')
part('C8','Device:C','1nF',C4,{1:'ADCP',2:'GND'},grid(9,0),0,(15.6,20.36),0,'Radio noise filter')
part('U5','local:LMV358','LMV358','Package_SO:VSSOP-8_3.0x3.0mm_P0.65mm',{1:'LEDA',2:'DN',3:'DP',4:'GND',5:'RXP',6:'RXN',7:'RXO',8:'VA'},D(141,17),0,(20.6,18.84),0,'Dual rail-to-rail op-amp, 3.3 V','LMV358IDGK or equal (VSSOP-8)')
part('R31','Device:R','1k',R4,{1:'DACN',2:'FN'},grid(0,1),0,(17.6,14.6),0,'Output filter')
part('R32','Device:R','1k',R4,{1:'DACP',2:'FP'},grid(1,1),0,(17.6,15.6),0,'Output filter')
part('C21','Device:C','1.5nF',C4,{1:'FP',2:'FN'},grid(2,1),0,(19.4,15.1),90,'Output filter')
part('R33','Device:R','22k 1%',R4,{1:'FN',2:'DN'},grid(3,1),0,(21.2,14.65),0,'Line driver')
part('R34','Device:R','22k 1%',R4,{1:'FP',2:'DP'},grid(4,1),0,(21.2,15.65),0,'Line driver')
part('R35','Device:R','2.2k 1%',R4,{1:'DN',2:'LEDK'},grid(5,1),0,(23.1,14.65),0,'Line driver')
part('R36','Device:R','2.2k 1%',R4,{1:'DP',2:'VB'},grid(6,1),0,(23.1,15.65),0,'Line driver')
part('R22','Device:R','5.6k',R4,{1:'VA',2:'VB'},grid(7,1),0,(27.1, 16.0),180,'LED bias')
part('R23','Device:R','1k',R4,{1:'VB',2:'GND'},grid(8,1),0,(25.15,15.0),0,'LED bias')
part('C22','Device:C','10uF 6.3V',C6,{1:'VB',2:'GND'},grid(9,1),0,(27.9,14.75),0,'LED bias')
part('C23','Device:C','100nF 16V',C4,{1:'VA',2:'GND'},grid(10,1),0,(25.15,17.0),0,'Op-amp supply')
# ---- Bluetooth chip ----
part('U1','local:AC6956C','AC6956C4','Package_DFN_QFN:QFN-32-1EP_4x4mm_P0.4mm_EP2.65x2.65mm_ThermalVias',{1:'VCOM',2:'DACP',3:'DACN',9:'LDO_IN',10:'VBAT',11:'BTAVDD',16:'RF_CHIP',17:'XI',18:'XO',14:'BTN',20:'LED',23:'USB_DM',24:'USB_DP',25:'VC',26:'HOOK',27:'RING_DET',28:'VA',30:'ADCP',31:'+3V3',32:'GND',33:'GND'},D(27,70),0,(14.05,15.15),180,'Bluetooth 5.1 Classic+LE audio chip with battery charger, 240 MHz, 512 KB flash. No Wi-Fi','JieLi AC6956C4 (LCSC C5339900)')
part('Y1','Device:Crystal_GND24','24MHz 12pF 10ppm','Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm',{1:'XO',2:'GND',3:'XI',4:'GND'},cap(-0.7,0),0,(8.9,14.5),0,'Crystal, 3225 size','24 MHz, CL 12 pF, 10 ppm, 3.2x2.5 mm')
part('C14','Device:C','10uF 10V',C8,{1:'VBAT',2:'GND'},cap(1,0),0,(17.35,8.85),90,'Chip supply')
part('C30','Device:C','1uF 10V',C4,{1:'VBAT',2:'GND'},cap(2,0),0,(16.35,11.5),90,'Chip supply')
part('C32','Device:C','1uF 6.3V',C4,{1:'BTAVDD',2:'GND'},cap(3,0),0,(15.3,11.5),90,'Radio supply 1.3 V')
part('C31','Device:C','4.7uF 6.3V',C4,{1:'+3V3',2:'GND'},cap(4,0),0,(16.0,18.4),0,'3.3 V made by the chip')
part('C33','Device:C','1uF 6.3V',C4,{1:'VCOM',2:'GND'},cap(5,0),0,(17.6,16.6),0,'Audio reference')
part('R30','Device:R','NF',R4,{1:'RF_CHIP',2:'RF_ANT'},cap(6,0),0,(12.65, 10.4),90,'Antenna choice: 0R here and R44 empty = printed antenna AE1')
part('R44','Device:R','0R',R4,{1:'RF_CON',2:'RF_CHIP'},D(91,83),0,(11.65, 11.85),0,'Antenna choice: 0R here and R30 empty = connector J3')
part('J3','Connector:Conn_Coaxial','U.FL','Connector_Coaxial:U.FL_Hirose_U.FL-R-SMT-1_Vertical',{1:'RF_CON',2:'GND'},D(103,82),0,(8.7, 10.3),180,'Connector for an external 2.4 GHz antenna (U.FL / IPEX 1 / MHF1)','Hirose U.FL-R-SMT-1(10) (LCSC C88373) or IPEX 20279-001E')
part('C44','Device:C','NF',C4,{1:'RF_CHIP',2:'GND'},cap(7,0),0,(13.75,11.83),0,'Antenna tuning, normally empty')
part('C45','Device:C','NF',C4,{1:'RF_ANT',2:'GND'},cap(8,0),0,(13.75, 8.95),0,'Antenna tuning, normally empty')
part('AE1','local:Antenna_IFA','PCB antenna','RF_Antenna:Texas_SWRA117D_2.4GHz_Left',{1:'RF_ANT',2:'GND'},D(100,72),0,(12.65, 6.75),0,'Printed on the board (TI SWRA117D)')
part('R2','Device:R','47k',R6,{1:'+3V3',2:'RING_DET'},cap(0,1.6),0,(12.6, 19.86),0,'Ring pull-up')
part('R3','Device:R','330R',R6,{1:'HOOK',2:'HOOK_A'},cap(1,1.6),0,(4.8, 20.35),0,'Hook LED current')
part('R19','Device:R','1k',R4,{1:'LED',2:'LED_A'},cap(2,1.6),0,(4.4, 12.65),180,'LED current')
part('D4','Device:LED','GREEN','LED_SMD:LED_0603_1608Metric',{1:'GND',2:'LED_A'},cap(3,1.6),90,(3.2, 11.35),0,'Status LED')
part('SW1','Switch:SW_Push','BUTTON','Button_Switch_SMD:SW_SPST_B3U-1000P',{1:'BTN',2:'GND'},cap(4.6,1.6),0,(4.0, 8.9),180,'Answer / hang up; hold 3 s to pair, 6 s to switch off','B3U-1000P or equal')
# ---- power, battery and USB ----
# USB 5 V goes only to the charger input of U1 (pin 9). U1 charges the battery and runs from the battery wire VBAT.
# Never connect +5V to VBAT with a diode or resistor: that would charge the battery without any control.
part('R42','Device:R','1R',R6,{1:'+5V',2:'LDO_IN'},D(142,49),0,(20.6,9.1),180,'Stops voltage peaks when USB is plugged in')
part('C47','Device:C','10uF 10V',C6,{1:'LDO_IN',2:'GND'},D(151,49),0,(20.6,10.6),0,'Charger input')
part('BT1','Device:Battery_Cell','3.7V Li-ion','Connector_JST:JST_PH_B2B-PH-K_1x02_P2.00mm_Vertical',{1:'VBAT',2:'BAT_N'},D(140,63),0,(2.3,15.7),0,'Battery socket; battery: 3.7 V lithium, 500 to 1200 mAh','JST B2B-PH-K-S (2.0 mm)')
part('U8','local:XB5353A','XB5353A','Package_TO_SOT_SMD:SOT-23-5',{2:'BAT_N',3:'BAT_V',4:'GND',5:'GND'},D(154,63),0,(9.0,18.6),0,'Battery protection: over-charge, over-discharge, short circuit, reversed battery','XySemi XB5353A (LCSC C80628)')
part('R43','Device:R','100R',R4,{1:'VBAT',2:'BAT_V'},D(142,76),0,(8.55,21.8),0,'Protection chip supply')
part('C46','Device:C','100nF 16V',C4,{1:'BAT_V',2:'BAT_N'},D(151,76),0,(8.55,20.85),0,'Protection chip supply')
# ---- caller number: hears the line while it is not taken. C49 and C50 are safety capacitors and cross the isolation gap
CY='local:Cap_Safety_2211'
part('C49','Device:C','470pF X1/Y2',CY,{1:'L_TIP_F',2:'CTA'},D(76,46),0,(15.75,28),90,'Caller number: safety capacitor across the isolation gap','Murata GA352QR7GF471KW01L (LCSC C441863)')
part('C50','Device:C','470pF X1/Y2',CY,{1:'L_RING',2:'CTB'},D(84,46),0,(19.05,28),90,'Caller number: safety capacitor across the isolation gap','Murata GA352QR7GF471KW01L (LCSC C441863)')
part('R47','Device:R','2.2M 1%',R12,{1:'CTA',2:'CIN'},D(92,46),0,(15.6,22.3),0,'Caller number input')
part('R48','Device:R','2.2M 1%',R12,{1:'CTB',2:'CIP'},D(100,46),0,(20.3,22.3),0,'Caller number input')
part('D6','local:BAV99DW','BAV99DW','Package_TO_SOT_SMD:SOT-363_SC-70-6',{1:'GND',2:'VC',3:'CIP',4:'GND',5:'VC',6:'CIN'},D(90,94),0,(24.45,22.15),0,'Protects the inputs of U9','BAV99DW (SOT-363)')
part('U9','local:LMV321','LMV321','Package_TO_SOT_SMD:SOT-353_SC-70-5',{1:'CIP',2:'GND',3:'CIN',4:'CID',5:'VC'},D(107,94),0,(27.8,22.15),0,'Caller number amplifier','LMV321IDCKR (SC-70-5)')
part('R49','Device:R','100k 1%',R4,{1:'CIN',2:'CID'},D(12,93.5),0,(30.65,23.05),180,'Caller number gain')
part('C56','Device:C','22pF',C4,{1:'CIN',2:'CID'},D(76,93.5),0,(30.65,22.1),180,'Keeps U9 stable')
part('R50','Device:R','100k 1%',R4,{1:'CIP',2:'CVM'},D(20,93.5),0,(30.65,21.15),180,'Caller number gain')
part('C54','Device:C','1uF 6.3V',C4,{1:'CVM',2:'GND'},D(28,93.5),0,(3.9,22.0),180,'Half supply')
part('R51','Device:R','100k',R4,{1:'VC',2:'CVM'},D(36,93.5),0,(11.6,23.05),0,'Half supply')
part('R52','Device:R','100k',R4,{1:'CVM',2:'GND'},D(44,93.5),0,(5.9,22.0),0,'Half supply')
part('C55','Device:C','100nF 16V',C4,{1:'VC',2:'GND'},D(52,93.5),0,(5.9,23.0),0,'Supply of U9')
part('R53','Device:R','10k',R4,{1:'CID',2:'CIDC'},D(60,93.5),0,(11.6,22.1),180,'Caller number to the audio input')
part('C53','Device:C','22nF',C4,{1:'CIDC',2:'ADCP'},D(68,93.5),0,(11.6,21.15),0,'Caller number to the audio input, weakens hum')
part('J2','Connector:USB_C_Receptacle_USB2.0_16P','USB-C','Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12',{**{k:'GND' for k in('A1','A12','B1','B12','S1')},**{k:'+5V' for k in('A4','A9','B4','B9')},'A5':'CC1','B5':'CC2','A6':'USB_DP','B6':'USB_DP','A7':'USB_DM','B7':'USB_DM'},D(126,60),0,(28.2,8.6),90,'5 V power and flashing','TYPE-C-31-M-12')
part('R17','Device:R','5.1k',R4,{1:'CC1',2:'GND'},D(142,90),0,(21.6, 11.9),180,'USB-C sink')
part('R18','Device:R','5.1k',R4,{1:'CC2',2:'GND'},D(151,90),0,(21.6, 12.9),180,'USB-C sink')
# The board is 3 mm longer than version H: the listening circuit sits in the new strip above the isolation gap.
# All positions below are written as in version H, except C49, C50 and the parts of the strip.
DY=3.0
for q in P:
    if q['pcb'][1]>=24 and q['ref'] not in('C49','C50'): q['pcb']=(q['pcb'][0],round(q['pcb'][1]+DY,3))
# explicit schematic wires in the line block (grid units); everything else uses labels
WIRES=[[(10,9),(11,9),(11,6),(12,6)],[(15,6),(32,6),(32,2),(31,2)],[(10,10),(11,10),(11,20),(36,20),(36,15)],
[(17,6),(17,11.5)],[(17,14.5),(17,20)],[(20,6),(20,7)],[(20,10),(20,11)],[(20,14),(20,15),(21,15)],[(21,17),(20,17),(20,20)],
[(31,4),(36,4),(36,9)],[(39,12),(40,12),(40,8),(52,8),(60,8),(60,9)],[(33,12),(32,12),(32,22),(61,22),(61,16)],
[(42,8),(42,13.5)],[(42,16.5),(42,22)],[(46,8),(46,9)],[(46,12),(46,15)],[(46,18),(46,22)],[(44,15),(46,15)],[(44,18),(44,22)],[(46,14),(48,14)],
[(51,12),(51,8)],[(51,16),(51,17)],[(51,20),(51,22)],[(54,8),(54,9.5)],[(54,12.5),(54,13.5)],[(54,16.5),(54,22)],[(60,12),(60,14),(61,14)]]
NETLBL={'L_TIP':(11,6),'L_TIP_F':(22,6),'L_RING':(13,20),'L_TIP_SW':(33,4),'L_LP':(48,8),'L_LN':(48,22),'L_GB':(46,13),'L_GE':(51,16.5),'L_Z':(54,13),'L_RXA':(60,13),'L_RD1':(20,10.5),'L_RD2':(20,14.5)}
BW,BH=32.0,50.0; ISO=(26.0,30.0)

ANT=(0,0,22.6,6.45)   # antenna area: no other copper
GNDPOLY=[(.3,7.22),(22.9,7.22),(22.9,3.0),(BW-.3,3.0),(BW-.3,ISO[0]-.4),(.3,ISO[0]-.4)]
PRE=('RF_CHIP','RF_ANT','RF_CON')   # routed by hand in gen_pcb.py
J3KEEP=(7.15,9.4,9.15,11.2)   # the part J3 has a keep-out here (all layers): no copper between its ground pads
NOTOP=[J3KEEP,(12.0,9.3,13.3,11.6),(10.9,11.3,12.5,12.4)]   # no tracks on the top layer under J3, R30 and R44
HVN=('CTA','CTB')   # can carry pulses: 0.5 mm distance
HAND={('BT1','1'),('R43','1'),('C49','2'),('R47','1'),('C50','2'),('R48','1')}   # battery + wire: also routed by hand (wide, on the bottom side, away from the antenna line)
