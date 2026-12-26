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
part('J1','Connector:6P4C','RJ11 6P4C','Connector_RJ:RJ14_Connfly_DS1133-S4_Horizontal',{2:'L_RING',3:'L_TIP'},g(6,10),0,(9.6,53.2),180,'Phone line socket, centre pair used','DS1133-S4 or equal')
part('RT1','Device:Polyfuse','250V 120mA PTC','local:PTC_Radial_P5.08mm',{1:'L_TIP',2:'L_TIP_F'},g(13.5,6),90,(27.6,47.3),0,'Telecom resettable fuse, 250 V','TRF250-120 or equal')
part('D1','Device:D_TVS','P3100SC','Diode_SMD:D_SMB',{1:'L_RING',2:'L_TIP_F'},g(17,13),90,(18.6,48.4),90,'Thyristor surge protector, 275 V standoff','Littelfuse P3100SCLRP (P3100SB is obsolete)')
part('C1','Device:C','100nF 250V X7R',C12,{1:'L_TIP_F',2:'L_RD1'},g(20,8.5),0,(7.5,46.05),180,'Ring coupling')
part('R1','Device:R','22k',R12,{1:'L_RD1',2:'L_RD2'},g(20,12.5),0,(2.9,46.05),180,'Ring current limit')
part('U4','Isolator:LTV-354T','LTV-354T','Package_SO:SO-4_4.4x3.6mm_P2.54mm',{1:'L_RD2',2:'L_RING',3:'GND',4:'RING_DET'},g(24,16),0,(12.0,40),90,'AC-input optocoupler, ring detect','LTV-354T / EL354N')
part('K1','local:PhotoMOS','AQY214S','Package_SO:SO-4_4.4x4.3mm_P2.54mm',{1:'HOOK_A',2:'GND',3:'L_TIP_SW',4:'L_TIP_F'},g(28,3),0,(4.8,40),270,'PhotoMOS 400 V, hook switch','AQY214S / APY214S / GAQY214S')
part('BR1','Diode_Bridge:MB6S','MB6S','Package_TO_SOT_SMD:TO-269AA',{1:'L_RING',2:'L_TIP_SW',3:'L_LP',4:'L_LN'},g(36,12),0,(26.9,52.6),0,'Bridge 600 V','MB6S')
part('D2','Device:D_Zener','SMF18A','Diode_SMD:D_SOD-123F',{1:'L_LP',2:'L_LN'},g(42,15),270,(22.45,56.7),0,'Clamp during hook transition','SMF18A (SOD-123FL)')
part('R4','Device:R','4.7k',R6,{1:'L_LP',2:'L_GB'},g(46,10.5),0,(17.6,56.3),0,'Gyrator bias')
part('R5','Device:R','3.3k',R6,{1:'L_GB',2:'L_LN'},g(46,16.5),0,(17.6,58),0,'Gyrator bias')
part('C4','Device:C','22uF 25V',C12,{1:'L_GB',2:'L_LN'},g(44,16.5),0,(18.4,54),0,'Gyrator filter')
part('Q1','Device:Q_NPN_BCE','BCX56','Package_TO_SOT_SMD:SOT-89-3',{1:'L_GB',2:'L_LP',3:'L_GE'},g(50,14),0,(28.6,58.2),0,'Holds DC loop current','BCX56 (SOT-89)')
part('R6','Device:R','22R 1/4W',R12,{1:'L_GE',2:'L_LN'},g(51,18.5),0,(22.2,59.1),0,'Gyrator emitter')
part('C5','Device:C','10uF 25V',C12,{1:'L_LP',2:'L_Z'},g(54,11),0,(12.2,46.05),0,'DC block for line termination')
part('R40','Device:R','820R 1%',R6,{1:'L_Z',2:'L_LN'},g(54,15),0,(17.6,59.7),0,'Line termination')
part('R41','Device:R','3.3k 1%',R6,{1:'L_LP',2:'L_RXA'},g(60,10.5),0,(21.2,61.1),0,'Receive optocoupler current')
part('U7','local:Opto','EL357N-B','Package_SO:SO-4_4.4x3.6mm_P2.54mm',{1:'L_RXA',2:'L_LN',3:'RXE',4:'+3V3'},g(64,15),0,(29.2,40),90,'Voice line to chip, by light','EL357N(B)(TA)-G or LTV-357T-B')
part('U6','local:Opto','EL357N-B','Package_SO:SO-4_4.4x3.6mm_P2.54mm',{1:'LEDA',2:'LEDK',3:'L_TXE',4:'L_LP'},D(165,17),0,(24.5,40),270,'Voice chip to line, by light','EL357N(B)(TA)-G or LTV-357T-B')
# bridge circuit that separates the two directions: R45 measures our own voice current, R46 + C48 subtract it at the LED of U7
part('R45','Device:R','100R 1%',R6,{1:'L_TXE',2:'L_LN'},D(22,33.5),90,(21.7,43.9),90,'Direction bridge: measures the voice we send')
part('R46','Device:R','1k 1%',R6,{1:'L_TXE',2:'L_HY'},D(38,33.5),90,(22.15,46.9),270,'Direction bridge: subtracts it at U7')
part('C48','Device:C','10uF 10V',C6,{1:'L_HY',2:'L_RXA'},D(54,33.5),90,(21.95,49.9),270,'Direction bridge: blocks DC')
C4='Capacitor_SMD:C_0402_1005Metric'; R4='Resistor_SMD:R_0402_1005Metric'

def grid(c,r): return D(87+6*c,15+13*r)     # block 2
def cap(c,r): return D(49+7*c,56+14*r)      # block 3
# ---- line driver and echo-cancelling receiver ----
part('R37','Device:R','220R 1%',R4,{1:'LEDK',2:'GND'},grid(0,0),0,(22.6,31.6),180,'Transmit LED current')
part('R38','Device:R','330R',R4,{1:'RXE',2:'GND'},grid(1,0),0,(29.1,35),0,'Receive load')
part('C24','Device:C','100nF 16V',C4,{1:'RXE',2:'RXP'},grid(2,0),0,(27.1,35),180,'Audio coupling')
part('R9','Device:R','100k',R4,{1:'RXP',2:'VMID'},grid(3,0),0,(25.15,35),180,'Bias')
part('R11','Device:R','10k 1%',R4,{1:'RXN',2:'RXO'},grid(4,0),0,(25.15,33),0,'Receive gain')
part('R12','Device:R','2k 1%',R4,{1:'RXN',2:'RXG'},grid(5,0),0,(25.15,34),0,'Receive gain')
part('C26','Device:C','2.2uF 6.3V',C4,{1:'RXG',2:'GND'},grid(6,0),0,(27.1,34),0,'Receive gain')
part('R24','Device:R','10k',R4,{1:'VA',2:'VMID'},grid(11,1),0,(28.9,32),0,'Half supply')
part('R25','Device:R','10k',R4,{1:'VMID',2:'GND'},grid(12,1),0,(29.1,34),0,'Half supply')
part('C25','Device:C','4.7uF 6.3V',C4,{1:'VMID',2:'GND'},grid(13,1),0,(29.1,33),0,'Half supply')
part('R21','Device:R','1k',R4,{1:'RXO',2:'ADC_LINE'},grid(7,0),0,(25.15,31),180,'Input filter')
part('C8','Device:C','4.7nF',C4,{1:'ADC_LINE',2:'GND'},grid(8,0),0,(31.4,29.2),0,'Input filter')
part('U5','local:LMV358','LMV358','Package_SO:VSSOP-8_3.0x3.0mm_P0.65mm',{1:'LEDA',2:'DN',3:'DP',4:'GND',5:'RXP',6:'RXN',7:'RXO',8:'VA'},D(149,17),0,(20.6,33.84),0,'Dual rail-to-rail op-amp, 3.3 V','LMV358IDGK or equal (VSSOP-8)')
part('R31','Device:R','1k',R4,{1:'DACN',2:'FN'},grid(0,1),0,(17.6,29.6),0,'Output filter')
part('R32','Device:R','1k',R4,{1:'DACP',2:'FP'},grid(1,1),0,(17.6,30.6),0,'Output filter')
part('C21','Device:C','1.5nF',C4,{1:'FP',2:'FN'},grid(2,1),0,(19.4,30.1),90,'Output filter')
part('R33','Device:R','22k 1%',R4,{1:'FN',2:'DN'},grid(3,1),0,(21.2,29.65),0,'Line driver')
part('R34','Device:R','22k 1%',R4,{1:'FP',2:'DP'},grid(4,1),0,(21.2,30.65),0,'Line driver')
part('R35','Device:R','2.2k 1%',R4,{1:'DN',2:'LEDK'},grid(5,1),0,(23.1,29.65),0,'Line driver')
part('R36','Device:R','2.2k 1%',R4,{1:'DP',2:'VB'},grid(6,1),0,(23.1,30.65),0,'Line driver')
part('R22','Device:R','5.6k',R4,{1:'VA',2:'VB'},grid(7,1),0,(27.1,31),180,'LED bias')
part('R23','Device:R','1k',R4,{1:'VB',2:'GND'},grid(8,1),0,(25.15,30),0,'LED bias')
part('C22','Device:C','10uF 6.3V',C6,{1:'VB',2:'GND'},grid(9,1),0,(27.9,29.75),0,'LED bias')
part('C23','Device:C','100nF 16V',C4,{1:'VA',2:'GND'},grid(10,1),0,(25.15,32),0,'Op-amp supply')

def ctl(c,r): return D(8+7.5*c,107+12*r)       # small parts, block 3 (Bluetooth)
B3=lambda x,y:D(x,y)
# ---- Bluetooth controller CC2564C ----
part('U1','local:CC2564C','CC2564CRVMR','local:TI_RVM_VQFNP-MR-76_8x8mm',{**{k:'GND' for k in('A10','A11','B9','B10','B3','B11','A24','A28','D1')},
 **{k:'+1V8' for k in('B25','B21','B22','B19','B18','A38','A34','A17')},**{k:'+3V3' for k in('B5','B6')},**{k:'MLDO' for k in('B7','B2','A9','A5')},
 **{k:'DIGLDO' for k in('A2','A3','B15','B26','B27','B35','B36')},'B1':'SRAMLDO','A8':'PPALDO','A7':'CLLDO','A12':'DCOLDO','B8':'RF_CHIP','B4':'BT_XP','A4':'BT_XM',
 'A6':'BT_EN_1V8','A25':'SLOWCLK_1V8','A26':'HCI_RX_1V8','A33':'HCI_TX_1V8','A32':'HCI_RTS_1V8','A29':'HCI_CTS_1V8','B24':'TX_DBG'},D(36,72),0,(14.4,21.2),180,'Bluetooth 5.1 BR/EDR + LE controller, 7 active devices, mSBC. No Wi-Fi','TI CC2564CRVMR (LCSC C2151624)')
def bc(c,r): return D(70+7*c,50+13*r)
for ref,val,net,c,r,pos,rot,ds in(('C83','1uF 6.3V','+3V3',0,0,(15.5,15.2),90,'Main supply'),('C81','1uF 6.3V','MLDO',1,0,(11.3,15.4),90,'1.8 V made inside U1'),('C82','1uF 6.3V','MLDO',2,0,(20.0,17.6),0,'1.8 V made inside U1'),
 ('C73','100nF 16V','SRAMLDO',3,0,(20.0,18.6),0,'Inner supply'),('C74','100nF 16V','PPALDO',4,0,(13.6,15.2),90,'Inner supply'),('C75','100nF 16V','CLLDO',5,0,(14.55,15.2),90,'Inner supply'),('C76','100nF 16V','DCOLDO',6,0,(8.9,19.1),180,'Inner supply'),
 ('C77','100nF 16V','DIGLDO',0,1,(20.0,19.6),0,'Inner logic supply'),('C78','470nF 6.3V','DIGLDO',1,1,(20.0,20.6),0,'Inner logic supply'),('C79','470nF 6.3V','DIGLDO',2,1,(8.9,21.3),180,'Inner logic supply'),('C80','100nF 16V','DIGLDO',3,1,(16.95,26.6),270,'Inner logic supply'),
 ('C84','100nF 16V','+1V8',4,1,(20.0,21.6),0,'1.8 V'),('C85','100nF 16V','+1V8',5,1,(8.9,22.4),180,'1.8 V'),('C86','100nF 16V','+1V8',6,1,(11.7,26.6),270,'1.8 V'),('C87','100nF 16V','+1V8',7,1,(15.9,26.6),270,'1.8 V')):
    part(ref,'Device:C',val,C4,{1:net,2:'GND'},bc(c,r),0,pos,rot,ds)
part('Y1','Device:Crystal_GND24','26MHz 10pF 10ppm','Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm',{1:'BT_XP',2:'GND',3:'BT_XM',4:'GND'},D(71,78),0,(18.15,13.6),0,'Clock of the Bluetooth chip','YXC X322526MMB4SI (LCSC C15192)')
part('C72','Device:C','12pF C0G',C4,{1:'BT_XP',2:'GND'},D(78,82),0,(17.4,15.75),0,'Crystal load')
part('C71','Device:C','12pF C0G',C4,{1:'BT_XM',2:'GND'},D(85,82),0,(21.1,12.75),0,'Crystal load')
part('C70','Device:C','22pF C0G',C4,{1:'RF_CHIP',2:'RF_FIN'},D(71,91),0,(12.6,15.9),90,'Radio coupling')
part('FL1','local:BPF','2450BP18C100C','local:Filter_Johanson_2450BP18C_3.2x1.6mm',{1:'GND',2:'RF_FIN',3:'GND',4:'RF_FOUT'},D(82,91),0,(12.6,12.45),90,'2.45 GHz band-pass filter','Johanson 2450BP18C100CE-AEC')
part('C68','Device:C','22pF C0G',C4,{1:'RF_CON',2:'RF_FOUT'},D(94,88),0,(11.2,9.4),0,'Antenna choice: fitted here = connector J3')
part('C69','Device:C','NF',C4,{1:'RF_FOUT',2:'RF_ANT'},D(94,99),0,(12.6,8.55),90,'Antenna choice: 22 pF here and C68 empty = printed antenna AE1')
part('J3','Connector:Conn_Coaxial','U.FL','Connector_Coaxial:U.FL_Hirose_U.FL-R-SMT-1_Vertical',{1:'RF_CON',2:'GND'},D(104,88),0,(7.9,9.7),180,'Connector for an external 2.4 GHz antenna (U.FL / IPEX 1 / MHF1)','Hirose U.FL-R-SMT-1(10) (LCSC C88373)')
part('AE1','local:Antenna_IFA','PCB antenna','RF_Antenna:Texas_SWRA117D_2.4GHz_Left',{1:'RF_ANT',2:'GND'},D(110,99),0,(12.6,6.75),0,'Printed on the board (TI SWRA117D)')
part('TP2','Connector:TestPoint','TX_DBG','TestPoint:TestPoint_Pad_D1.0mm',{1:'TX_DBG'},D(64,99),0,(13.6,29.0),0,'Test pad of the Bluetooth chip')
# ---- level shifter 3.3 V <-> 1.8 V ----
part('U3','local:AVC4T245','SN74AVC4T245PW','Package_SO:TSSOP-16_4.4x5mm_P0.65mm',{1:'+3V3',2:'+3V3',3:'GND',4:'BT_RX',5:'BT_CTS',6:'BT_TX',7:'BT_RTS',8:'GND',9:'GND',10:'HCI_RTS_1V8',11:'HCI_TX_1V8',12:'HCI_CTS_1V8',13:'HCI_RX_1V8',14:'GND',15:'GND',16:'+1V8'},D(138,58),0,(24.9,23.2),180,'Level shifter between controller and Bluetooth chip','TI SN74AVC4T245PWR (LCSC C81461)')
def lv(c,r): return D(128+7*c,74+12*r)
part('C88','Device:C','100nF 16V',C4,{1:'+3V3',2:'GND'},lv(0,0),0,(25.1,19.4),0,'Level shifter supply')
part('C89','Device:C','100nF 16V',C4,{1:'+1V8',2:'GND'},lv(1,0),0,(23.0,19.4),180,'Level shifter supply')
part('R70','Device:R','4.7k 1%',R4,{1:'SLOWCLK_3V3',2:'SLOWCLK_1V8'},lv(2,0),0,(21.4,27.3),180,'3.3 V to 1.8 V')
part('R71','Device:R','5.6k 1%',R4,{1:'SLOWCLK_1V8',2:'GND'},lv(2,1),0,(21.4,28.3),0,'3.3 V to 1.8 V')
part('R72','Device:R','4.7k 1%',R4,{1:'BT_EN',2:'BT_EN_1V8'},lv(3,0),0,(24.0,27.3),180,'3.3 V to 1.8 V')
part('R73','Device:R','5.6k 1%',R4,{1:'BT_EN_1V8',2:'GND'},lv(3,1),0,(24.0,28.3),0,'3.3 V to 1.8 V')
# ---- controller STM32H523 ----
part('U2','local:STM32H523CEU6','STM32H523CEU6','Package_DFN_QFN:QFN-48-1EP_7x7mm_P0.5mm_EP5.6x5.6mm_ThermalVias',{1:'+3V3',3:'LSE_IN',4:'LSE_OUT',5:'HSE_IN',6:'HSE_OUT',7:'NRST',8:'GND',9:'VDDA',10:'BT_RTS',11:'BT_CTS',12:'BT_RX',13:'BT_TX',
 14:'DACP',15:'DACN',16:'ADC_LINE',17:'ADC_CID',18:'BAT_SENSE',19:'USB_SENSE',20:'SLOWCLK_3V3',21:'BT_EN',22:'VCAP',23:'GND',24:'+3V3',25:'RING_DET',26:'POL_DET',27:'HOOK',28:'VA',29:'LED',30:'LOG_TX',31:'LOG_RX',32:'USB_DM',33:'USB_DP',
 34:'SWDIO',35:'GND',36:'+3V3',37:'SWCLK',44:'KEY',45:'KEY',46:'VCAP',47:'GND',48:'+3V3',49:'GND'},D(178,72),0,(34.4,22.8),0,'Controller 250 MHz, 512 KB flash, 272 KB RAM','ST STM32H523CEU6 (LCSC C26082147)')
def mc(c,r): return D(160+7*c,101+12*r)
part('Y2','Device:Crystal_GND24','26MHz 10pF 10ppm','Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm',{1:'HSE_IN',2:'GND',3:'HSE_OUT',4:'GND'},D(131,101),0,(28.0,14.1),0,'Clock of the controller','YXC X322526MMB4SI (LCSC C15192)')
part('C92','Device:C','12pF C0G',C4,{1:'HSE_IN',2:'GND'},D(139,101),0,(24.9,15.2),180,'Crystal load')
part('C93','Device:C','12pF C0G',C4,{1:'HSE_OUT',2:'GND'},D(146,101),0,(31.2,13.25),0,'Crystal load')
part('Y3','Device:Crystal','32.768kHz 12.5pF','Crystal:Crystal_SMD_3215-2Pin_3.2x1.5mm',{1:'LSE_IN',2:'LSE_OUT'},D(131,113),0,(28.0,18.7),180,'Slow clock for both chips','Epson Q13FC13500004 (LCSC C32346)')
part('C90','Device:C','18pF C0G',C4,{1:'LSE_IN',2:'GND'},D(139,113),0,(26.4,17.0),180,'Crystal load')
part('C91','Device:C','18pF C0G',C4,{1:'LSE_OUT',2:'GND'},D(146,113),0,(29.3,17.0),0,'Crystal load')
for ref,val,net,c,r,pos,rot,fp in(('C94','100nF 16V','+3V3',0,0,(31.5,17.7),90,C4),('C96','100nF 16V','+3V3',1,0,(37.3,17.7),90,C4),('C98','100nF 16V','+3V3',2,0,(37.35,28.1),270,C4),('C99','4.7uF 6.3V','+3V3',3,0,(38.35,28.1),270,C4),
 ('C95','2.2uF 6.3V','VCAP',4,0,(32.6,17.7),90,C4),('C97','2.2uF 6.3V','VCAP',5,0,(36.35,28.1),270,C4),('C100','1uF 6.3V','VDDA',1,1,(29.5,27.5),180,C4),('C108','100nF 16V','VDDA',2,1,(29.5,28.4),180,C4),('C101','100nF 16V','NRST',3,1,(29.5,26.6),180,C4)):
    part(ref,'Device:C',val,fp,{1:net,2:'GND'},mc(c,r),0,pos,rot,'Controller supply' if net!='NRST' else 'Reset')
part('FB1','Device:FerriteBead','600R 100MHz',R4.replace('Resistor_SMD:R_','Inductor_SMD:L_'),{1:'+3V3',2:'VDDA'},mc(0,1),0,(27.4,28.4),180,'Clean supply for the converters','BLM15AG601SN1D or equal')
part('R76','Device:R','100k 1%',R4,{1:'VBAT',2:'BAT_SENSE'},D(86,114),0,(39.6,26.4),180,'Battery voltage / 2')
part('R77','Device:R','100k 1%',R4,{1:'BAT_SENSE',2:'GND'},D(94,114),0,(34.35,28.1),270,'Battery voltage / 2')
part('C107','Device:C','100nF 16V',C4,{1:'BAT_SENSE',2:'GND'},D(102,114),0,(35.35,28.1),270,'Battery voltage / 2')
part('J4','Connector_Generic:Conn_02x03_Odd_Even','DEBUG','Connector:Tag-Connect_TC2030-IDC-NL_2x03_P1.27mm_Vertical',{1:'+3V3',2:'SWDIO',3:'NRST',4:'SWCLK',5:'GND',6:'LOG_TX'},D(207,101),0,(4.6,25.6),0,'Debug pads: Tag-Connect TC2030-NL. Pin 6 = log output','no part, only pads')
part('TP1','Connector:TestPoint','LOG_RX','TestPoint:TestPoint_Pad_D1.0mm',{1:'LOG_RX'},D(218,101),0,(9.4,28.0),0,'Test pad')
part('SW1','Switch:SW_Push','BUTTON','Button_Switch_SMD:SW_SPST_B3U-1000P',{1:'+3V3',2:'KEY'},D(207,70),0,(3.4,14.6),0,'Answer / hang up; pairing; hold while USB is plugged in = flash mode','Omron B3U-1000P or equal')
part('R80','Device:R','10k',R4,{1:'KEY',2:'GND'},D(216,75),0,(6.7,16.4),0,'Button and BOOT0 rest at 0 V')
part('R19','Device:R','1k',R4,{1:'LED',2:'LED_A'},D(204,84),0,(4.6,18.4),180,'LED current')
part('D4','Device:LED','GREEN','LED_SMD:LED_0603_1608Metric',{1:'GND',2:'LED_A'},D(212,86),90,(1.9,18.4),0,'Status LED')
part('R2','Device:R','47k',R6,{1:'+3V3',2:'RING_DET'},D(204,51),0,(12.6,34.86),0,'Ring pull-up')
part('R51','Device:R','47k',R4,{1:'+3V3',2:'POL_DET'},D(222,15),0,(15.6,34.4),0,'Polarity pull-up')
part('R3','Device:R','330R',R6,{1:'HOOK',2:'HOOK_A'},D(218,51),0,(4.8,35.35),0,'Hook LED current')
# ---- line polarity: tells that the called person has answered ----
part('R50','Device:R','10k',R6,{1:'L_TIP_SW',2:'L_PA'},D(191,20),90,(38.6,46.2),0,'Polarity detector current')
part('D6','Device:D','1N4148WS','Diode_SMD:D_SOD-323',{1:'L_PB',2:'L_PA'},D(200,20),180,(38.6,48.4),0,'Polarity detector','1N4148WS (LCSC C2128)')
part('U10','local:Opto','EL357N-B','Package_SO:SO-4_4.4x3.6mm_P2.54mm',{1:'L_PB',2:'L_RING',3:'GND',4:'POL_DET'},D(214,21),0,(18.2,40),90,'Line polarity by light','EL357N(B)(TA)-G or LTV-357T-B')
# ---- listening to the line while the telephone is on the hook (caller number) ----
CY='local:C_2211_5728Metric'; R8='Resistor_SMD:R_0805_2012Metric'
def sn(c,r): return D(181+7*c,17+13*r)
part('C60','Device:C','220pF X1/Y2',CY,{1:'L_TIP_F',2:'CID_T'},D(16,130),90,(34.4,40),90,'Safety capacitor over the isolation gap','Murata GA352QR7GF221KW31L or FK21X221K502EEG (LCSC C7466501)')
part('C61','Device:C','220pF X1/Y2',CY,{1:'L_RING',2:'CID_R'},D(16,138),90,(41.8,40),90,'Safety capacitor over the isolation gap','Murata GA352QR7GF221KW31L or FK21X221K502EEG (LCSC C7466501)')
part('R60','Device:R','10k',R8,{1:'CID_T',2:'CID_N'},D(24,130),90,(34.4,34.7),90,'Surge current limit')
part('R61','Device:R','10k',R8,{1:'CID_R',2:'CID_P'},D(24,138),90,(41.8,34.7),90,'Surge current limit')
part('U15','Power_Protection:USBLC6-2SC6','USBLC6-2SC6','Package_TO_SOT_SMD:SOT-23-6',{1:'CID_N',2:'GND',3:'CID_P',4:'CID_P',5:'+3V3',6:'CID_N'},D(104,152),0,(38.1,34.75),0,'Input protection','ST USBLC6-2SC6 or equal')
part('U9','local:LMV358','LMV358','Package_SO:VSSOP-8_3.0x3.0mm_P0.65mm',{1:'CID_1',2:'CID_N',3:'CID_P',4:'GND',5:'VREF',6:'CID_2N',7:'CID_2',8:'+3V3'},D(70,140),0,(37.4,31.05),0,'Listening amplifier, always on','LMV358IDGK or equal (VSSOP-8)')
def cd(c,r): return D(125+7*c,46+13*r)
S2=lambda c:D(184+6.5*c,43.5)
SN={'R62':(70,130,90),'C62':(70,126,90),'R63':(40,143,0),'C63':(48,143,0),'C64':(84,138,90),'R64':(91,138,90),'R65':(82,146.5,0),'C65':(88,146.5,0),'R66':(100.5,140,90),'C66':(104,143,0),'R67':(30,143.5,0),'R68':(30,150.5,0),'C67':(37,150.5,0),'C106':(92,128,0)}
for ref,sym,val,a,b,pos,rot,ds in(('R62','R','100k 1%','CID_N','CID_1',(32.7,31.15),180,'First stage'),('C62','C','82pF C0G','CID_N','CID_1',(32.7,30.2),180,'First stage'),('R63','R','100k 1%','CID_P','VREF',(32.4,33.05),180,'First stage'),('C63','C','82pF C0G','CID_P','VREF',(32.7,32.1),180,'First stage'),
 ('C64','C','10nF 25V','CID_1','CID_A',(41.75,28.9),0,'High-pass'),('R64','R','15k 1%','CID_A','CID_2N',(43.65,28.9),0,'Second stage'),('R65','R','220k 1%','CID_2','CID_2N',(43.65,29.85),0,'Second stage'),('C65','C','82pF C0G','CID_2','CID_2N',(41.75,29.85),180,'Second stage'),
 ('R66','R','1k','CID_2','ADC_CID',(41.75,30.8),0,'Input filter'),('C66','C','4.7nF','ADC_CID','GND',(43.65,30.8),0,'Input filter'),('R67','R','47k','+3V3','VREF',(41.75,31.75),0,'Half supply'),('R68','R','47k','VREF','GND',(43.65,31.75),0,'Half supply'),('C67','C','1uF 6.3V','VREF','GND',(44.2,33.6),90,'Half supply'),('C106','C','100nF 16V','+3V3','GND',(40.6,28.2),90,'Amplifier supply')):
    x,y,q=SN[ref]; part(ref,'Device:'+sym,val,(R4 if sym=='R' else C4),{1:a,2:b},D(x,y),q,pos,rot,ds)
# ---- power: USB-C, charger, battery, regulators ----
def pw(c,r): return D(126+8*c,128+13*r)
part('J2','Connector:USB_C_Receptacle_USB2.0_16P','USB-C','Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12',{**{k:'GND' for k in('A1','A12','B1','B12','S1')},**{k:'+5V' for k in('A4','A9','B4','B9')},'A5':'CC1','B5':'CC2','A6':'USB_DP','B6':'USB_DP','A7':'USB_DM','B7':'USB_DM'},D(122,142),0,(41.7,8.6),90,'5 V power and flashing','TYPE-C-31-M-12 (LCSC C165948)')
part('R17','Device:R','5.1k',R4,{1:'CC1',2:'GND'},D(134,128),0,(33.6,11.6),180,'USB-C sink')
part('R18','Device:R','5.1k',R4,{1:'CC2',2:'GND'},D(134,140),0,(33.6,6.2),180,'USB-C sink')
part('U14','Power_Protection:USBLC6-2SC6','USBLC6-2SC6','Package_TO_SOT_SMD:SOT-23-6',{1:'USB_DM',2:'GND',3:'USB_DP',4:'USB_DP',5:'+5V',6:'USB_DM'},D(145,151),0,(32.6,8.6),0,'USB protection','ST USBLC6-2SC6 or equal')
part('R42','Device:R','1R 1/4W',R12,{1:'+5V',2:'V5F'},D(143,128),0,(34.6,4.1),180,'Stops voltage peaks when USB is plugged in')
part('C47','Device:C','10uF 10V',C6,{1:'V5F',2:'GND'},D(151,128),0,(31.0,4.2),180,'5 V input')
part('U13','local:TP4054','TP4054','Package_TO_SOT_SMD:SOT-23-5',{1:'CHRG_N',2:'GND',3:'VBAT',4:'V5F',5:'PROG'},D(166,129),0,(29.0,7.2),0,'Battery charger 4.2 V, 200 mA','TP4054 (LCSC C668215) or LTC4054-4.2')
part('R74','Device:R','5.1k 1%',R4,{1:'PROG',2:'GND'},D(178,129),0,(30.0,9.6),0,'Charge current 200 mA')
part('R75','Device:R','2.2k',R4,{1:'V5F',2:'CHRG_A'},D(185,129),0,(40.1,1.5),0,'Charge LED current')
part('D7','Device:LED','RED','LED_SMD:LED_0603_1608Metric',{1:'CHRG_N',2:'CHRG_A'},D(192,129),90,(43.1,1.5),180,'Red = battery is charging')
part('D5','Device:D_Schottky','SS14','Diode_SMD:D_SMA',{1:'SYS',2:'V5F'},D(203,126),180,(28.4,1.95),0,'USB feeds the board','SS14 (LCSC C2480)')
part('Q2','Transistor_FET:AO3401A','AO3401A','Package_TO_SOT_SMD:SOT-23',{1:'V5F',2:'SYS',3:'VBAT'},D(203,136),0,(25.0,5.6),180,'Battery feeds the board only without USB','AO3401A (LCSC C15127)')
part('R81','Device:R','100k',R4,{1:'V5F',2:'GND'},D(213,128),0,(28.2,4.4),0,'Gate rest')
part('R78','Device:R','100k',R4,{1:'V5F',2:'USB_SENSE'},D(221,128),0,(31.0,11.0),180,'USB present')
part('R79','Device:R','100k',R4,{1:'USB_SENSE',2:'GND'},D(221,139),0,(31.0,12.0),0,'USB present')
part('U11','Regulator_Linear:TLV70033_SOT23-5','RT9013-33','Package_TO_SOT_SMD:SOT-23-5',{1:'SYS',2:'GND',3:'SYS',5:'+3V3'},D(167,152),0,(25.2,9.6),180,'3.3 V regulator, 500 mA','Richtek RT9013-33GB (LCSC C47773)')
part('C102','Device:C','4.7uF 10V',C6,{1:'SYS',2:'GND'},D(156,152),0,(27.0,11.9),180,'Regulator input')
part('C103','Device:C','10uF 6.3V',C6,{1:'+3V3',2:'GND'},D(178,152),0,(23.6,12.1),180,'3.3 V')
part('U12','Regulator_Linear:TLV70018_SOT23-5','RT9013-18','Package_TO_SOT_SMD:SOT-23-5',{1:'+3V3',2:'GND',3:'+3V3',5:'+1V8'},D(196,143),0,(20.6,9.6),180,'1.8 V regulator','Richtek RT9013-18GB (LCSC C59969)')
part('C104','Device:C','1uF 6.3V',C4,{1:'+3V3',2:'GND'},D(186,142),0,(20.8,11.7),0,'Regulator input')
part('C105','Device:C','4.7uF 6.3V',C4,{1:'+1V8',2:'GND'},D(207,142),0,(17.4,9.6),270,'1.8 V')
part('BT1','Device:Battery_Cell','3.7V Li-ion','Connector_JST:JST_PH_B2B-PH-K_1x02_P2.00mm_Vertical',{1:'VBAT',2:'BAT_N'},D(20,114),0,(42.7,19.6),90,'Battery socket; battery: 3.7 V lithium, 500 to 1200 mAh','JST B2B-PH-K-S (2.0 mm)')
part('U8','local:XB5353A','XB5353A','Package_TO_SOT_SMD:SOT-23-5',{2:'BAT_N',3:'BAT_V',4:'GND',5:'GND'},D(42,114),0,(42.9,23.9),0,'Battery protection: over-charge, over-discharge, short circuit, reversed battery','XySemi XB5353A (LCSC C80628)')
part('R43','Device:R','100R',R4,{1:'VBAT',2:'BAT_V'},D(62,114),0,(43.7,26.4),0,'Protection chip supply')
part('C46','Device:C','100nF 16V',C4,{1:'BAT_V',2:'BAT_N'},D(71,114),0,(43.7,27.4),0,'Protection chip supply')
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
 [(85.5,138),(89.5,138)],[(92.5,138),(96,138),(96,150),(63,150),(63,142),(66,142)],[(82,148),(82,150)],[(88,148),(88,150)],[(74,140),(99,140)],[(82,140),(82,145)],[(88,140),(88,145)],[(102,140),(106,140)],[(104,140),(104,141.5)],
 [(221,129.5),(221,137.5)],[(142,75.5),(142,84.5)],[(149,75.5),(149,84.5)],[(94,89.5),(94,97.5)]]
NETLBL2={'L_PA':(194,20),'L_PB':(204,20),'POL_DET':(226,20),'CID_T':(18.5,130),'CID_R':(18.5,138),'CID_N':(50,130),'CID_P':(52,138),'CID_1':(78,134),'VREF':(42,147),'CID_A':(86.5,138),'CID_2N':(70,150),'CID_2':(90,140),'ADC_CID':(106,140),'USB_SENSE':(221,133),'SLOWCLK_1V8':(142,80),'BT_EN_1V8':(149,80),'RF_FOUT':(94,93)}
BW,BH=45.5,62.0; ISO=(38.0,42.0)

ANT=(0,0,22.6,6.45)   # antenna area: no other copper
GNDPOLY=[(.3,7.22),(22.9,7.22),(22.9,.3),(BW-.3,.3),(BW-.3,ISO[0]-.4),(.3,ISO[0]-.4)]
V18POLY=[(7.6,19.55),(18.9,19.55),(18.9,8.4),(22.3,8.4),(22.3,18.3),(23.9,18.3),(23.9,27.6),(7.6,27.6)]     # 1.8 V area on inner layer 2, the rest of that layer is 3.3 V
PRE=('RF_CHIP','RF_FIN','RF_FOUT','RF_ANT','RF_CON')   # routed by hand in gen_pcb.py
J3KEEP=(6.35,8.8,8.35,10.6)   # the part J3 has a keep-out here (all layers): no copper between its ground pads
NOTOP=[J3KEEP,(12.1,7.4,13.1,16.3),(8.4,8.9,12.6,10.2)]   # no tracks on the top layer along the antenna line
HAND=set()
WIDE=('+5V','V5F','SYS','VBAT','BAT_N')      # routed 0.35 mm wide
PLANE={'GND':'In1','+3V3':'In2','+1V8':'In2'}     # these nets reach their pads through vias to the inner layers
# small parts moved by legalize.py so that no courtyards overlap (reference: x, y)
NUDGE={'C104':(20.80,11.40),'U12':(20.60,9.20),'C102':(27.00,11.86),'U11':(24.81,9.39),'R81':(27.86,4.40),'Q2':(24.94,5.61),'D5':(28.29,2.12),'U13':(28.95,7.20),'C47':(30.31,4.64),'R42':(34.11,4.10),'U14':(33.09,8.60),'C106':(40.43,28.20),'R68':(43.75,31.79),'R67':(41.85,31.79),'C66':(43.73,30.80),'R66':(41.85,30.81),'C65':(41.83,29.84),'R65':(43.71,29.83),'R64':(43.72,28.85),'C64':(41.84,28.86),'R80':(6.77,16.40),'C101':(29.32,26.54),'C108':(29.50,28.46),'Y2':(28.00,14.33),'C88':(25.06,19.40),'C71':(21.20,12.75),'C72':(17.40,15.80),'C75':(14.74,15.20),'C74':(13.60,15.90),'C81':(11.30,15.90),'C83':(15.60,15.20),'R36':(23.10,30.57),'R35':(23.10,29.59),'R34':(21.20,30.57),'R33':(21.20,29.59),'R37':(22.60,31.55),}
for p in P:
    if p['ref'] in NUDGE: p['pcb']=NUDGE[p['ref']]
