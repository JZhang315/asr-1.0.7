"""Single source of truth: every part, its pins->nets, schematic position and PCB position."""
NAME='b7-phone-bridge-4x'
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
import json,os
EX=float(os.environ.get('EX','2'))     # board length: 58 mm + EX
PL=os.environ.get('PLACEMENT','placement.json')
FREE=json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)),PL))) if os.path.exists(os.path.join(os.path.dirname(os.path.abspath(__file__)),PL)) else {}
MOV=[]      # parts that place.cpp may move
FREE.setdefault('_U2',{})
def free(ref,*a,**k):        # position comes from placement.json (made by place.py)
    x,y,r=FREE.get(ref,(16,60,0)); MOV.append(ref); part(ref,*a[:6],(x,y),r,*a[6:],**k)
def fp_(ref,sym,val,fp,nets,sch,pcb,prot,desc='',mpn=''): part(ref,sym,val,fp,nets,sch,0,pcb,prot,desc,mpn)
R=lambda ref,val,fp,a,b,sch,desc,mpn='':free(ref,'Device:R',val,fp,{1:a,2:b},sch,0,desc,mpn)
Cc=lambda ref,val,fp,a,b,sch,desc,mpn='':free(ref,'Device:C',val,fp,{1:a,2:b},sch,0,desc,mpn)
def grid(c,r): return D(76+6*c,15+13*r)     # block 2
# ---- line driver and echo-cancelling receiver ----
R('R37','220R 1%',R4,'LEDK','GND',grid(0,0),'Transmit LED current')
R('R38','330R',R4,'RXE','GND',grid(1,0),'Receive load')
Cc('C24','100nF 16V',C4,'RXE','RXP',grid(2,0),'Audio coupling')
R('R9','100k',R4,'RXP','VMID',grid(3,0),'Bias')
R('R11','10k 1%',R4,'RXN','RXO',grid(4,0),'Receive gain')
R('R12','2k 1%',R4,'RXN','RXG',grid(5,0),'Receive gain')
Cc('C26','2.2uF 6.3V',C4,'RXG','GND',grid(6,0),'Receive gain')
R('R24','10k',R4,'VA','VMID',grid(11,1),'Half supply')
R('R25','10k',R4,'VMID','GND',grid(12,1),'Half supply')
Cc('C25','4.7uF 6.3V',C4,'VMID','GND',grid(13,1),'Half supply')
R('R21','1k',R4,'RXO','ADC_LINE',grid(7,0),'Input filter')
Cc('C8','10nF',C4,'ADC_LINE','GND',grid(8,0),'Input filter')
free('U5','local:LMV358','LMV358','Package_SO:VSSOP-8_3.0x3.0mm_P0.65mm',{1:'LEDA',2:'DN',3:'DP',4:'GND',5:'RXP',6:'RXN',7:'RXO',8:'VA'},D(141,17),0,'Dual rail-to-rail op-amp, 3.3 V','LMV358IDGK or equal (VSSOP-8)')
R('R31','1k',R4,'DACN','FN',grid(0,1),'Output filter')
R('R32','1k',R4,'DACP','FP',grid(1,1),'Output filter')
Cc('C21','10nF',C4,'FP','FN',grid(2,1),'Output filter: takes the 210 kHz switching out of the voice')
R('R33','22k 1%',R4,'FN','DN',grid(3,1),'Line driver')
R('R34','22k 1%',R4,'FP','DP',grid(4,1),'Line driver')
R('R35','2.2k 1%',R4,'DN','LEDK',grid(5,1),'Line driver')
R('R36','2.2k 1%',R4,'DP','VB',grid(6,1),'Line driver')
R('R22','5.6k',R4,'VA','VB',grid(7,1),'LED bias')
R('R23','1k',R4,'VB','GND',grid(8,1),'LED bias')
Cc('C22','10uF 6.3V',C6,'VB','GND',grid(9,1),'LED bias')
Cc('C23','100nF 16V',C4,'VA','GND',grid(10,1),'Op-amp supply')
# ---- Bluetooth chip (USB on the board, never on the socket) ----
def bt(c,r): return D(52+7*c,56+14*r)       # block 3
UX,UY=13.65,18.9
V33='+3V3'
part('U1','local:RTL8761BUV','RTL8761BUV','Package_DFN_QFN:QFN-32-1EP_4x4mm_P0.4mm_EP2.65x2.65mm_ThermalVias',
 {1:V33,2:'BT_DM',3:'BT_DP',4:V33,8:V33,11:'S_EE',12:'BT_EN',13:'V12',14:V33,15:'RF_IO',16:'V12',17:'V12',18:'BXI',19:'BXO',21:'S_TM',23:'S_LDO',24:V33,25:'PCM_TX',26:'PCM_RX',27:'PCM_SYNC',28:'PCM_CLK',30:V33,31:'V12',32:'V12R',33:'GND'},
 D(27,70),0,(UX,UY),180,'Bluetooth 5 Classic + LE controller with USB. No Wi-Fi','Realtek RTL8761BUV-CG (LCSC C2687140)')
free('Y1','Device:Crystal_GND24','40MHz 12pF 10ppm','Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm',{1:'BXO',2:'GND',3:'BXI',4:'GND'},bt(-1,0),0,'Crystal of the Bluetooth chip','40 MHz, CL 12 pF, 10 ppm, 3.2x2.5 mm')
Cc('C70','15pF C0G',C4,'BXI','GND',bt(0.2,0),'Crystal load')
Cc('C71','15pF C0G',C4,'BXO','GND',bt(1.2,0),'Crystal load')
Cc('C60','4.7uF 6.3V',C4,V33,'GND',bt(2.2,0),'Regulator input, pin 1')
Cc('C61','100nF 16V',C4,V33,'GND',bt(3.2,0),'USB supply, pin 4')
Cc('C62','100nF 16V',C4,V33,'GND',bt(4.2,0),'Supply, pin 8')
Cc('C63','100nF 16V',C4,V33,'GND',bt(5.2,0),'Supply, pins 24 and 30')
Cc('C64','4.7uF 6.3V',C4,V33,'GND',bt(6.2,0),'Radio amplifier supply, pin 14')
free('L1','Device:R','0R',R6,{1:'V12R',2:'V12'},bt(7.4,0),0,'0R = the chip works as linear regulator (datasheet figure 6). Space for a 2.2 uH coil','0R 0603')
Cc('C65','100nF 16V',C4,'V12R','GND',bt(8.4,0),'Regulator output, pin 32')
Cc('C66','4.7uF 6.3V',C4,'V12','GND',bt(0.2,1),'1.26 V, pin 31')
Cc('C67','100nF 16V',C4,'V12','GND',bt(1.2,1),'1.26 V, pin 13')
Cc('C68','100nF 16V',C4,'V12','GND',bt(2.2,1),'1.26 V, pin 16')
Cc('C69','100nF 16V',C4,'V12','GND',bt(3.2,1),'1.26 V, pin 17')
R('R56','10k',R4,'S_EE','GND',bt(4.2,1),'Start setting: no outside memory')
R('R57','10k',R4,'S_TM','GND',bt(5.2,1),'Start setting: normal mode')
R('R58','10k',R4,'BT_EN','GND',bt(6.2,1),'Keeps the Bluetooth chip off until the program starts')
R('R59','NF',R4,'S_LDO','GND',bt(7.2,1),'Regulator setting, normally empty')
# antenna: datasheet figure 14 (1.2 pF - 2.7 nH - 1.2 pF, 22 pF), then the choice of antenna
fp_('C44','Device:C','1.2pF C0G',C4,{1:'RF_IO',2:'GND'},bt(0.2,2),(11.55,15.85),180,'Antenna filter')
fp_('L2','Device:L','2.7nH','Inductor_SMD:L_0402_1005Metric',{1:'RF_IO',2:'RF_M'},bt(1.4,2),(12.65,14.95),90,'Antenna filter','2.7 nH 0402, high frequency type')
fp_('C58','Device:C','1.2pF C0G',C4,{1:'RF_M',2:'GND'},bt(2.6,2),(13.75,14.1),0,'Antenna filter')
fp_('C57','Device:C','22pF C0G',C4,{1:'RF_M',2:'RF_SW'},bt(3.8,2),(12.65,13.25),90,'Antenna coupling')
fp_('R30','Device:R','NF',R4,{1:'RF_SW',2:'RF_ANT'},bt(5,2),(12.65,10.4),90,'Antenna choice: 0R here and R44 empty = printed antenna AE1')
fp_('R44','Device:R','0R',R4,{1:'RF_CON',2:'RF_SW'},bt(5,2.8),(11.65,11.85),0,'Antenna choice: 0R here and R30 empty = connector J3')
part('J3','Connector:Conn_Coaxial','U.FL','Connector_Coaxial:U.FL_Hirose_U.FL-R-SMT-1_Vertical',{1:'RF_CON',2:'GND'},D(100,95),0,(8.7,10.3),180,'Connector for an external 2.4 GHz antenna (U.FL / IPEX 1 / MHF1)','Hirose U.FL-R-SMT-1(10) (LCSC C88373) or IPEX 20279-001E')
fp_('C45','Device:C','NF',C4,{1:'RF_ANT',2:'GND'},bt(6.4,2),(13.75,8.95),0,'Antenna tuning, normally empty')
part('AE1','local:Antenna_IFA','PCB antenna','RF_Antenna:Texas_SWRA117D_2.4GHz_Left',{1:'RF_ANT',2:'GND'},D(108,86),0,(12.65,6.75),0,'Printed on the board (TI SWRA117D)')
# ---- controller (block 5) ----
def mc(c,r): return D(60+7*c,113+14*r)
U2N={1:V33,2:'CXI',3:'CXO',4:'NRST',5:V33,6:'KEY',7:'PCM_TX',8:'BAT_SENSE',9:'USB_SENSE',10:'ADC_LINE',11:'ADC_CID',12:'DACP',13:'DACN',14:'VA',15:'HOOK',16:'LED',17:V33,18:'VC',19:'LOG_TX',20:'RING_DET',21:'MCU_DM',22:'MCU_DP',23:'SWDIO',24:'SWCLK',25:'BT_EN',26:'USB_SEL',27:'CHG',29:'PCM_SYNC',30:'PCM_CLK',31:'KEY',32:'PCM_RX',33:'GND'}
# these pins may be exchanged by place.py: pin -> allowed signals. ADC inputs: pins 6-15; voice output: TMR3 on pins 12-15. Fixed: pins that the ROM program or a special function needs
_adc,_any=['BAT_SENSE','ADC_LINE','ADC_CID'],['KEY','VA','HOOK','LED','VC','BT_EN','USB_SEL','CHG','']
FLEX={**{k:_adc+_any for k in(6,8,10,11)},**{k:_adc+_any+['DACP','DACN'] for k in(12,13,14,15)},**{k:_any for k in(16,18,25,26,27,28)}}
for k,v in FREE.get('_U2',{}).items(): U2N.pop(int(k),None); v and U2N.__setitem__(int(k),v)
free('U2','local:AT32F402K','AT32F402KCU7-4','Package_DFN_QFN:QFN-32-1EP_4x4mm_P0.4mm_EP2.65x2.65mm_ThermalVias',U2N,D(28,127),0,'Controller, Cortex-M4F 216 MHz, 256 KB flash, 102 KB RAM, USB host. No Wi-Fi','Artery AT32F402KCU7-4 (LCSC C29780440)')
free('Y2','Device:Crystal_GND24','12MHz 20pF 10ppm','Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm',{1:'CXO',2:'GND',3:'CXI',4:'GND'},mc(-0.6,0),0,'Crystal of the controller','12 MHz, CL 20 pF, 10 ppm, 3.2x2.5 mm (LCSC C9002)')
Cc('C77','33pF C0G',C4,'CXI','GND',mc(0.6,0),'Crystal load')
Cc('C78','33pF C0G',C4,'CXO','GND',mc(1.6,0),'Crystal load')
Cc('C72','4.7uF 6.3V',C4,V33,'GND',mc(2.6,0),'Controller supply')
Cc('C73','100nF 16V',C4,V33,'GND',mc(3.6,0),'Controller supply, pin 1')
Cc('C74','100nF 16V',C4,V33,'GND',mc(4.6,0),'Controller supply, pin 17')
Cc('C75','1uF 6.3V',C4,V33,'GND',mc(5.6,0),'Analog supply, pin 5')
Cc('C76','100nF 16V',C4,'NRST','GND',mc(6.6,0),'Reset')
part('SW1','Switch:SW_Push','BUTTON','Button_Switch_SMD:SW_SPST_B3U-1000P',{1:'KEY',2:V33},mc(-0.4,1),0,(4.0,8.9),180,'Answer / hang up; hold to pair or switch off; hold while USB is plugged in: programming','B3U-1000P or equal')
R('R60','3.3k',R4,'KEY','GND',mc(1,1),'Button low level (also start setting of the controller)')
R('R61','1M 1%',R4,'VBAT','BAT_SENSE',mc(2,1),'Battery voltage')
R('R62','1M 1%',R4,'BAT_SENSE','GND',mc(3,1),'Battery voltage')
Cc('C79','100nF 16V',C4,'BAT_SENSE','GND',mc(4,1),'Battery voltage')
R('R63','10k',R4,'+5V','USB_SENSE',mc(5,1),'USB present?')
R('R2','47k',R4,V33,'RING_DET',mc(6,1),'Ring pull-up')
R('R3','330R',R4,'HOOK','HOOK_A',mc(7,1),'Hook LED current')
R('R19','1k',R4,'LED','LED_A',mc(1,2),'LED current')
part('D4','Device:LED','GREEN','LED_SMD:LED_0603_1608Metric',{1:'GND',2:'LED_A'},mc(2.2,2),90,(3.2,11.35),0,'Status LED')
# USB switch: the controller has one USB port. SEL low = socket J2 (programming), high = Bluetooth chip
free('U12','local:USB_Switch','FSUSB42UMX','Package_DFN_QFN:UQFN-10_1.4x1.8mm_P0.4mm',{1:'MCU_DP',2:'MCU_DM',3:'GND',4:'USB_DM',5:'USB_DP',6:'BT_DM',7:'BT_DP',8:'GND',9:V33,10:'USB_SEL'},D(97,141),0,'Joins the USB port of the controller to the Bluetooth chip, or to the socket for programming','FSUSB42UMX or BL1532TQFN (UQFN-10 1.4x1.8 mm; same pins)')
Cc('C80','100nF 16V',C4,V33,'GND',mc(3.4,2),'USB switch supply')
R('R64','10k',R4,'USB_SEL','GND',mc(4.4,2),'After reset: socket J2')
for i,(n,t) in enumerate((('SWDIO','Debug data'),('SWCLK','Debug clock'),('NRST','Reset'),('LOG_TX','Log output 921600 baud'),('GND','Ground'))): free(f'TP{i+1}','Connector:TestPoint',n,'TestPoint:TestPoint_Pad_D1.0mm',{1:n},mc(1+1.6*i,3.2),0,'Test pad: '+t)
# ---- power, battery and USB ----
# USB 5 V goes to the charger U10 and through D7 to SYS. Q2 joins the battery to SYS only when USB is missing.
# Never connect +5V to VBAT with a diode or resistor: that would charge the battery without any control.
def pw(c,r): return D(122+8.5*c,86+13*r)
R('R42','1R',R6,'+5V','CHG_IN',D(142,49),'Stops voltage peaks when USB is plugged in')
Cc('C47','4.7uF 10V',C6,'CHG_IN','GND',D(151,49),'Charger input')
free('U10','local:TP4054','TP4054','Package_TO_SOT_SMD:SOT-23-5',{2:'GND',3:'VBAT',4:'CHG_IN',5:'PROG'},D(172,51),0,'Lithium battery charger, 4.2 V','TP4054 (SOT-23-5)')
R('R65','5.1k 1%',R4,'PROG','CHG',D(186,51),'Charging current 196 mA; the controller switches the charging on and off here')
free('D7','Device:D_Schottky','B5819WS','Diode_SMD:D_SOD-323',{1:'SYS',2:'+5V'},pw(0,0),0,'USB feeds the board','B5819WS (SOD-323)')
free('Q2','Device:Q_PMOS_GSD','AO3401A','Package_TO_SOT_SMD:SOT-23',{1:'+5V',2:'SYS',3:'VBAT'},pw(1.3,0),0,'Battery feeds the board when USB is missing','AO3401A')
R('R54','4.7k',R4,'+5V','GND',pw(2.6,0),'Switches Q2 on when USB is removed')
free('U11','local:ME6211','ME6211C33M5G','Package_TO_SOT_SMD:SOT-23-5',{1:'SYS',2:'GND',3:'SYS',5:V33},D(172,86),0,'3.3 V regulator, 500 mA','ME6211C33M5G-N (LCSC C82942)')
Cc('C82','10uF 10V',C6,'SYS','GND',pw(3.6,0),'Regulator input')
Cc('C83','10uF 6.3V',C6,V33,'GND',pw(4.4,0),'Regulator output')
Cc('C14','10uF 10V',C6,'VBAT','GND',D(160,49),'Battery side')
part('BT1','Device:Battery_Cell','3.7V Li-ion','Connector_JST:JST_PH_B2B-PH-K_1x02_P2.00mm_Vertical',{1:'VBAT',2:'BAT_N'},D(140,63),0,(2.3,15.7),0,'Battery socket; battery: 3.7 V lithium, 500 to 1200 mAh','JST B2B-PH-K-S (2.0 mm)')
free('U8','local:XB5353A','XB5353A','Package_TO_SOT_SMD:SOT-23-5',{2:'BAT_N',3:'BAT_V',4:'GND',5:'GND'},D(154,63),0,'Battery protection: over-charge, over-discharge, short circuit, reversed battery','XySemi XB5353A (LCSC C80628)')
R('R43','100R',R4,'VBAT','BAT_V',D(142,75),'Protection chip supply')
Cc('C46','100nF 16V',C4,'BAT_V','BAT_N',D(151,75),'Protection chip supply')
# ---- caller number: hears the line while it is not taken. C49 and C50 are safety capacitors and cross the isolation gap
CY='local:Cap_Safety_2211'; UP=8.0+EX
part('C49','Device:C','470pF X1/Y2',CY,{1:'L_TIP_F',2:'CTA'},D(76,46),0,(15.75,28+UP),90,'Caller number: safety capacitor across the isolation gap','Murata GA352QR7GF471KW01L (LCSC C441863)')
part('C50','Device:C','470pF X1/Y2',CY,{1:'L_RING',2:'CTB'},D(84,46),0,(19.05,28+UP),90,'Caller number: safety capacitor across the isolation gap','Murata GA352QR7GF471KW01L (LCSC C441863)')
part('R47','Device:R','2.2M 1%',R12,{1:'CTA',2:'CIN'},D(92,46),0,(15.6,22.3+UP),0,'Caller number input')
part('R48','Device:R','2.2M 1%',R12,{1:'CTB',2:'CIP'},D(100,46),0,(20.3,22.3+UP),0,'Caller number input')
part('D6','local:BAV99DW','BAV99DW','Package_TO_SOT_SMD:SOT-363_SC-70-6',{1:'GND',2:'VC',3:'CIP',4:'GND',5:'VC',6:'CIN'},D(90,46+48),0,(24.45,22.15+UP),0,'Protects the inputs of U9','BAV99DW (SOT-363)')
part('U9','local:LMV321','LMV321','Package_TO_SOT_SMD:SOT-353_SC-70-5',{1:'CIP',2:'GND',3:'CIN',4:'CID',5:'VC'},D(74,94),0,(27.8,22.15+UP),0,'Caller number amplifier','LMV321IDCKR (SC-70-5)')
fp_('R49','Device:R','470k 1%',R4,{1:'CIN',2:'CID'},D(12,93.5),(30.65,23.05+UP),180,'Caller number gain')
fp_('C56','Device:C','22pF',C4,{1:'CIN',2:'CID'},D(62,93.5),(30.65,22.1+UP),180,'Keeps U9 stable')
fp_('R50','Device:R','470k 1%',R4,{1:'CIP',2:'CVM'},D(20,93.5),(30.65,21.15+UP),180,'Caller number gain')
Cc('C54','1uF 6.3V',C4,'CVM','GND',D(28,93.5),'Half supply')
R('R51','100k',R4,'VC','CVM',D(36,93.5),'Half supply')
R('R52','100k',R4,'CVM','GND',D(44,93.5),'Half supply')
Cc('C55','100nF 16V',C4,'VC','GND',D(52,93.5),'Supply of U9')
R('R53','10k',R4,'CID','ADC_CID',D(36,87),'Caller number filter')
Cc('C53','1nF',C4,'ADC_CID','GND',D(44,87),'Caller number filter')
part('J2','Connector:USB_C_Receptacle_USB2.0_16P','USB-C','Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12',{**{k:'GND' for k in('A1','A12','B1','B12','S1')},**{k:'+5V' for k in('A4','A9','B4','B9')},'A5':'CC1','B5':'CC2','A6':'USB_DP','B6':'USB_DP','A7':'USB_DM','B7':'USB_DM'},D(126,60),0,(28.2,8.6),90,'5 V power and programming','TYPE-C-31-M-12')
R('R17','5.1k',R4,'CC1','GND',D(160,75),'USB-C sink')
R('R18','5.1k',R4,'CC2','GND',D(168,75),'USB-C sink')
# the parts of the telephone side above are written with the positions of the one-watch board, version H
DY=11.0+EX
for q in P:
    if q['pcb'][1]>=24 and q['ref'] not in('C49','C50') and q['ref'] not in MOV and any(n.startswith('L_') for n in q['nets'].values()): q['pcb']=(q['pcb'][0],round(q['pcb'][1]+DY,3))
# explicit schematic wires in the line block (grid units); everything else uses labels
WIRES=[[(10,9),(11,9),(11,6),(12,6)],[(15,6),(32,6),(32,2),(31,2)],[(10,10),(11,10),(11,20),(36,20),(36,15)],
[(17,6),(17,11.5)],[(17,14.5),(17,20)],[(20,6),(20,7)],[(20,10),(20,11)],[(20,14),(20,15),(21,15)],[(21,17),(20,17),(20,20)],
[(31,4),(36,4),(36,9)],[(39,12),(40,12),(40,8),(52,8),(60,8),(60,9)],[(33,12),(32,12),(32,22),(61,22),(61,16)],
[(42,8),(42,13.5)],[(42,16.5),(42,22)],[(46,8),(46,9)],[(46,12),(46,15)],[(46,18),(46,22)],[(44,15),(46,15)],[(44,18),(44,22)],[(46,14),(48,14)],
[(51,12),(51,8)],[(51,16),(51,17)],[(51,20),(51,22)],[(54,8),(54,9.5)],[(54,12.5),(54,13.5)],[(54,16.5),(54,22)],[(60,12),(60,14),(61,14)]]
NETLBL={'L_TIP':(11,6),'L_TIP_F':(22,6),'L_RING':(13,20),'L_TIP_SW':(33,4),'L_LP':(48,8),'L_LN':(48,22),'L_GB':(46,13),'L_GE':(51,16.5),'L_Z':(54,13),'L_RXA':(60,13),'L_RD1':(20,10.5),'L_RD2':(20,14.5)}
BW,BH=32.0,58.0+EX; ISO=(34.0+EX,38.0+EX)

ANT=(0,0,22.6,6.45)   # antenna area: no other copper
GNDPOLY=[(.3,7.22),(22.9,7.22),(22.9,3.0),(BW-.3,3.0),(BW-.3,ISO[0]-.4),(.3,ISO[0]-.4)]
PRE=('RF_IO','RF_M','RF_SW','RF_ANT','RF_CON')   # routed by hand in gen_pcb.py
J3KEEP=(7.15,9.4,9.15,11.2)   # the part J3 has a keep-out here (all layers): no copper between its ground pads
NOTOP=[J3KEEP,(12.0,9.3,13.3,15.6),(10.9,11.3,12.5,12.4)]   # no tracks on the top layer near the antenna line
HVN=('CTA','CTB')   # can carry pulses: 0.5 mm distance
HAND={('C49','2'),('R47','1'),('C50','2'),('R48','1')}   # routed by hand
