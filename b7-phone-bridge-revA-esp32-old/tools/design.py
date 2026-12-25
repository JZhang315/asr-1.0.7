"""Single source of truth: every part, its pins->nets, schematic position and PCB position."""
NAME='b7-phone-bridge'
G=2.54
LX,LY=6,8          # line block origin on the sheet, in 2.54 mm grid units
def g(x,y):
    if x>=45: x+=3   # leave room for text beside C4
    return ((x+LX)*G,(y+LY)*G)
P=[]
def part(ref,sym,val,fp,nets,sch,rot,pcb,prot,desc='',mpn=''):
    P.append(dict(ref=ref,sym=sym,val=val,fp=fp,nets={str(k):v for k,v in nets.items()},sch=sch,rot=rot,pcb=pcb,prot=prot,desc=desc,mpn=mpn))
R6='Resistor_SMD:R_0603_1608Metric'; R12='Resistor_SMD:R_1206_3216Metric'
C6='Capacitor_SMD:C_0603_1608Metric'; C8='Capacitor_SMD:C_0805_2012Metric'; C12='Capacitor_SMD:C_1206_3216Metric'
# ---- telephone line side (isolated) ----
part('J1','Connector:6P4C','RJ11 6P4C','Connector_RJ:RJ14_Connfly_DS1133-S4_Horizontal',{2:'L_RING',3:'L_TIP'},g(6,10),0,(9.6,49.2),180,'Phone line socket, centre pair used','DS1133-S4 or equal')
part('RT1','Device:Polyfuse','250V 120mA PTC','local:PTC_Radial_P5.08mm',{1:'L_TIP',2:'L_TIP_F'},g(13.5,6),90,(4.8,40.3),0,'Telecom resettable fuse, 250 V','TRF250-120 or equal')
part('D1','Device:D_TVS','P3100SB','Diode_SMD:D_SMB',{1:'L_RING',2:'L_TIP_F'},g(17,13),90,(18.6,45.4),90,'Thyristor surge protector, 275 V standoff','P3100SB or equal')
part('C1','Device:C','100nF 250V X7R',C12,{1:'L_TIP_F',2:'L_RD1'},g(20,8.5),0,(12.6,41.8),0,'Ring coupling')
part('R1','Device:R','22k',R12,{1:'L_RD1',2:'L_RD2'},g(20,12.5),0,(12.6,39.2),180,'Ring current limit')
part('U4','Isolator:LTV-354T','LTV-354T','Package_SO:SO-4_4.4x3.6mm_P2.54mm',{1:'L_RD2',2:'L_RING',3:'GND',4:'RING_DET'},g(24,16),0,(12.0,33),90,'AC-input optocoupler, ring detect','LTV-354T / EL354N')
part('K1','local:PhotoMOS','AQY214S','Package_SO:SO-4_4.4x4.3mm_P2.54mm',{1:'HOOK_A',2:'GND',3:'L_TIP_SW',4:'L_TIP_F'},g(28,3),0,(4.8,33),270,'PhotoMOS 400 V, hook switch','AQY214S / APY214S / GAQY214S')
part('BR1','Diode_Bridge:MB6S','MB6S','Package_TO_SOT_SMD:TO-269AA',{1:'L_RING',2:'L_TIP_SW',3:'L_LP',4:'L_LN'},g(36,12),0,(26.9,44.0),0,'Bridge 600 V','MB6S')
part('D2','Device:D_Zener','SMAJ18A','Diode_SMD:D_SMA',{1:'L_LP',2:'L_LN'},g(42,15),270,(27.6,56.0),0,'Clamp during hook transition','SMAJ18A')
part('R4','Device:R','4.7k',R6,{1:'L_LP',2:'L_GB'},g(46,10.5),0,(17.9,57.0),0,'Gyrator bias')
part('R5','Device:R','3.3k',R6,{1:'L_GB',2:'L_LN'},g(46,16.5),0,(21.6,57.0),0,'Gyrator bias')
part('C4','Device:C','22uF 25V',C12,{1:'L_GB',2:'L_LN'},g(44,16.5),0,(19.2,54.9),0,'Gyrator filter')
part('Q1','Device:Q_NPN_BCE','BCP56','Package_TO_SOT_SMD:SOT-223-3_TabPin2',{1:'L_GB',2:'L_LP',3:'L_GE'},g(50,14),0,(27.0,50.4),0,'Holds DC loop current','BCP56')
part('R6','Device:R','22R 1/4W',R12,{1:'L_GE',2:'L_LN'},g(51,18.5),0,(19.2,52.4),0,'Gyrator emitter')
part('C5','Device:C','10uF 25V',C12,{1:'L_LP',2:'L_XP'},g(54.5,8),90,(18.6,39.2),90,'DC block for transformer')
part('T1','local:LineTransformer','SM-LP-5001','local:Bourns_SM-LP-5001',{1:'L_XP',3:'L_LN',4:'SB',6:'SA'},g(61,14),0,(27.2,33),90,'600:600 line transformer, 2 kVrms','Bourns SM-LP-5001')
# ---- hybrid (2-wire to 4-wire) ----
part('D3','Device:D_TVS','ESD 5V','Diode_SMD:D_SOD-323',{1:'SB',2:'SA'},g(68,14),90,(20.3,29.75),0,'Codec protection','PESD5V0S1BA or equal')
part('R7','Device:R','180R 1%',R6,{1:'SA',2:'OUTP'},g(72.5,12),90,(26.4,23.6),90,'Line matching')
part('R8','Device:R','180R 1%',R6,{1:'SB',2:'OUTN'},g(72.5,16),90,(28.1,23.6),90,'Line matching')
part('R9','Device:R','3.3k 1%',R6,{1:'SA',2:'MP'},g(72.5,8),90,(23.0,23.6),90,'Echo cancel network')
part('R10','Device:R','5.1k 1%',R6,{1:'MP',2:'OUTN'},g(79.5,4),90,(26.4,20.4),90,'Echo cancel network')
part('R11','Device:R','3.3k 1%',R6,{1:'SB',2:'MN'},g(72.5,20),90,(24.7,23.6),90,'Echo cancel network')
part('R12','Device:R','5.1k 1%',R6,{1:'MN',2:'OUTP'},g(79.5,24),90,(28.1,20.4),90,'Echo cancel network')
part('C6','Device:C','1uF 16V',C6,{1:'MP',2:'MIC1P'},g(79.5,8),90,(23.0,20.4),90,'Mic input coupling')
part('C7','Device:C','1uF 16V',C6,{1:'MN',2:'MIC1N'},g(79.5,20),90,(24.7,20.4),90,'Mic input coupling')
# ---- digital / audio ----
D=lambda x,y:(x*G,y*G)
gn={n:'GND' for n in [1,2,27]+list(range(38,56))}
part('U1','local:ESP32-MINI-1','ESP32-MINI-1-N4','local:ESP32-MINI-1',{**gn,3:'+3V3',8:'EN',14:'BTN',15:'HOOK',20:'LED',21:'MCLK',22:'RING_DET',29:'DSDIN',30:'LRCK',31:'ASDOUT',32:'SCLK',33:'SCL',34:'SDA',35:'RXD',36:'TXD'},D(27,62),0,(8.0,12.7),0,'Bluetooth Classic + BLE module','ESP32-MINI-1-N4 (LCSC C2980305)')
part('U2','local:ES8311','ES8311','Package_DFN_QFN:VQFN-20-1EP_3x3mm_P0.4mm_EP1.7x1.7mm_ThermalVias',{1:'SCL',2:'MCLK',3:'+3V3',4:'+3V3',5:'GND',6:'SCLK',7:'ASDOUT',8:'LRCK',9:'DSDIN',10:'GND',11:'AVDD',12:'OUTP',13:'OUTN',14:'DACVREF',15:'ADCVREF',16:'VMID',17:'MIC1N',18:'MIC1P',19:'SDA',20:'GND',21:'GND'},D(86,60),0,(18.3,22.6),270,'Mono audio codec','ES8311 (LCSC C962342)')
part('U3','Regulator_Linear:AP2112K-3.3','AP2112K-3.3','Package_TO_SOT_SMD:SOT-23-5',{1:'+5V',2:'GND',3:'+5V',5:'+3V3'},D(148,50),0,(18.7,11.0),180,'3.3 V 600 mA LDO','AP2112K-3.3 / ME6211C33')
part('J2','Connector:USB_C_Receptacle_USB2.0_16P','USB-C 5V','Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12',{**{k:'GND' for k in('A1','A12','B1','B12','S1')},**{k:'+5V' for k in('A4','A9','B4','B9')},'A5':'CC1','B5':'CC2'},D(126,60),0,(28.2,12.2),90,'Power input','TYPE-C-31-M-12')
part('J3','Connector_Generic:Conn_01x06','PROG','Connector_PinHeader_1.27mm:PinHeader_1x06_P1.27mm_Vertical',{1:'+3V3',2:'GND',3:'TXD',4:'RXD',5:'EN',6:'MCLK'},D(150,86),0,(24.0,4.5),90,'Programming pads (leave empty)')
part('R2','Device:R','47k',R6,{1:'+3V3',2:'RING_DET'},D(47,54),0,(11.6,27.85),0,'Ring pull-up')
part('R3','Device:R','330R',R6,{1:'HOOK',2:'HOOK_A'},D(53,54),0,(4.8,28.2),0,'Hook LED current')
part('R14','Device:R','4.7k',R6,{1:'+3V3',2:'SCL'},D(59,54),0,(18.0,16.8),0,'I2C pull-up')
part('R15','Device:R','4.7k',R6,{1:'+3V3',2:'SDA'},D(65,54),0,(21.0,18.05),0,'I2C pull-up')
part('R16','Device:R','10k',R6,{1:'+3V3',2:'EN'},D(47,66),0,(1.4,21.6),90,'Enable pull-up')
part('C18','Device:C','1uF 16V',C6,{1:'EN',2:'GND'},D(53,66),0,(3.2,21.6),90,'Enable delay')
part('C16','Device:C','22uF 6.3V',C8,{1:'+3V3',2:'GND'},D(47,78),0,(16.95,7.3),0,'Module supply')
part('C17','Device:C','100nF 16V',C6,{1:'+3V3',2:'GND'},D(53,78),0,(16.9,5.5),0,'Module supply')
part('R19','Device:R','1k',R6,{1:'LED',2:'LED_A'},D(59,66),0,(12.7,21.6),90,'LED current')
part('D4','Device:LED','GREEN','LED_SMD:LED_0603_1608Metric',{1:'GND',2:'LED_A'},D(59,78),90,(12.9,25.0),90,'Status LED')
part('SW1','Switch:SW_Push','PAIR / TAKE LINE','Button_Switch_SMD:SW_Push_1P1T_XKB_TS-1187A',{1:'BTN',2:'GND'},D(65,84),0,(7.8,23.7),0,'User button','TS-1187A')
part('C8','Device:C','100nF 16V',C6,{1:'+3V3',2:'GND'},D(104,54),0,(17.6,19.2),180,'Codec digital supply')
part('R13','Device:R','2.2R',R6,{1:'+3V3',2:'AVDD'},D(104,66),0,(16.0,29.35),0,'Analog supply filter')
part('C9','Device:C','1uF 16V',C6,{1:'AVDD',2:'GND'},D(110,66),0,(16.9,26.5),270,'Codec analog supply')
part('C13','Device:C','10uF 10V',C8,{1:'AVDD',2:'GND'},D(110,54),0,(15.1,26.6),270,'Codec analog supply')
part('C10','Device:C','1uF 16V',C6,{1:'DACVREF',2:'GND'},D(104,78),0,(18.4,26.5),270,'Reference')
part('C11','Device:C','1uF 16V',C6,{1:'ADCVREF',2:'GND'},D(110,78),0,(20.75,26.9),0,'Reference')
part('C12','Device:C','1uF 16V',C6,{1:'VMID',2:'GND'},D(104,90),0,(21.15,24.45),270,'Reference')
part('C14','Device:C','10uF 10V',C8,{1:'+5V',2:'GND'},D(138,72),0,(21.0,8.0),0,'LDO input')
part('C15','Device:C','10uF 10V',C8,{1:'+3V3',2:'GND'},D(144,72),0,(21.0,5.9),0,'LDO output')
part('R17','Device:R','5.1k',R6,{1:'CC1',2:'GND'},D(150,72),0,(22.2,15.8),90,'USB-C sink')
part('R18','Device:R','5.1k',R6,{1:'CC2',2:'GND'},D(156,72),0,(20.5,15.8),90,'USB-C sink')
# explicit schematic wires in the line block (grid units); everything else uses labels
WIRES=[[(10,9),(11,9),(11,6),(12,6)],[(15,6),(32,6),(32,2),(31,2)],[(10,10),(11,10),(11,20),(36,20),(36,15)],
[(17,6),(17,11.5)],[(17,14.5),(17,20)],[(20,6),(20,7)],[(20,10),(20,11)],[(20,14),(20,15),(21,15)],[(21,17),(20,17),(20,20)],
[(31,4),(36,4),(36,9)],[(39,12),(40,12),(40,8),(53,8)],[(33,12),(32,12),(32,22),(57,22),(57,16)],
[(42,8),(42,13.5)],[(42,16.5),(42,22)],[(46,8),(46,9)],[(46,12),(46,15)],[(46,18),(46,22)],[(44,15),(46,15)],[(44,18),(44,22)],[(46,14),(48,14)],
[(51,12),(51,8)],[(51,16),(51,17)],[(51,20),(51,22)],[(56,8),(57,8),(57,12)],
[(65,12),(71,12)],[(65,16),(71,16)],[(68,12),(68,12.5)],[(68,15.5),(68,16)],[(70,12),(70,8),(71,8)],[(70,16),(70,20),(71,20)],
[(74,8),(78,8)],[(76,8),(76,4),(78,4)],[(74,20),(78,20)],[(76,20),(76,24),(78,24)]]
NETLBL={'L_TIP':(11,6),'L_TIP_F':(22,6),'L_RING':(13,20),'L_TIP_SW':(33,4),'L_LP':(48,8),'L_LN':(48,22),'L_GB':(46,13),'L_GE':(51,16.5),'L_XP':(57,10),'L_RD1':(20,10.5),'L_RD2':(20,14.5),'SA':(66,12),'SB':(66,16),'MP':(75,8),'MN':(75,20)}
BW,BH=32.0,58.0; ISO=(31.0,35.0)

GNDPOLY=[(.3,5.9),(15.6,5.9),(15.6,4.8),(22.5,4.8),(22.5,3.2),(BW-.3,3.2),(BW-.3,ISO[0]-.4),(.3,ISO[0]-.4)]
