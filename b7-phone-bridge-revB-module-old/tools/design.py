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
part('D3','Device:D_TVS','ESD 5V','Diode_SMD:D_SOD-323',{1:'SB',2:'SA'},g(68,14),90,(18.1,29.87),0,'Audio input protection','PESD5V0S1BA or equal')
part('R7','Device:R','180R 1%',R6,{1:'SA',2:'SPKP'},g(72.5,12),90,(20.3,10.4),90,'Line matching')
part('R8','Device:R','180R 1%',R6,{1:'SB',2:'SPKN'},g(72.5,16),90,(21.95,10.4),90,'Line matching')
part('R9','Device:R','3.3k 1%',R6,{1:'SA',2:'MP'},g(72.5,8),90,(17.0,10.4),90,'Echo cancel network')
part('R10','Device:R','5.1k 1%',R6,{1:'MP',2:'SPKN'},g(79.5,4),90,(20.3,7.4),90,'Echo cancel network')
part('R11','Device:R','3.3k 1%',R6,{1:'SB',2:'MN'},g(72.5,20),90,(18.65,10.4),90,'Echo cancel network')
part('R12','Device:R','5.1k 1%',R6,{1:'MN',2:'SPKP'},g(79.5,24),90,(21.95,7.4),90,'Echo cancel network')
part('C6','Device:C','1uF 16V',C6,{1:'MP',2:'MICP'},g(79.5,8),90,(17.0,7.4),90,'Mic input coupling')
part('C7','Device:C','1uF 16V',C6,{1:'MN',2:'MICN'},g(79.5,20),90,(18.65,7.4),90,'Mic input coupling')
# ---- Bluetooth module, controller, power ----
D=lambda x,y:(x*G,y*G)
part('U1','local:FSC-BT1036C','FSC-BT1036C','local:FSC-BT1036C',{**{n:'GND' for n in(1,22,32,50,52)},33:'+3V3',38:'BT_TX',37:'BT_RX',49:'SPKP',48:'SPKN',43:'MICP',44:'MICN'},D(27,62),0,(8.0,13.45),0,'Bluetooth 5.2 dual-mode audio module, no Wi-Fi','Feasycom FSC-BT1036C')
part('U2','local:CH32V003F4U6','CH32V003F4U6','Package_DFN_QFN:QFN-20-1EP_3x3mm_P0.4mm_EP1.65x1.65mm_ThermalVias',{1:'NRST',4:'GND',21:'GND',6:'+3V3',19:'BT_RX',20:'BT_TX',11:'SENSE',16:'TONE',9:'HOOK',8:'RING_DET',13:'BTN',14:'LED',15:'SWIO'},D(86,60),0,(18.6,21.5),0,'Controller: ring, hook switch, button, tones','CH32V003F4U6 (LCSC C5299908)')
part('U3','Regulator_Linear:AP2112K-3.3','AP2112K-3.3','Package_TO_SOT_SMD:SOT-23-5',{1:'+5V',2:'GND',3:'+5V',5:'+3V3'},D(148,50),0,(18.5,14.6),180,'3.3 V LDO','ME6211C33M5G or AP2112K-3.3')
part('J2','Connector:USB_C_Receptacle_USB2.0_16P','USB-C 5V','Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12',{**{k:'GND' for k in('A1','A12','B1','B12','S1')},**{k:'+5V' for k in('A4','A9','B4','B9')},'A5':'CC1','B5':'CC2'},D(126,60),0,(28.2,8.6),90,'Power input','TYPE-C-31-M-12')
part('J3','Connector_Generic:Conn_01x06','PROG','Connector_PinHeader_1.27mm:PinHeader_1x06_P1.27mm_Vertical',{1:'+3V3',2:'GND',3:'SWIO',4:'BT_TX',5:'BT_RX',6:'NRST'},D(150,86),0,(24.4,15.65),90,'Programming pads (leave empty)')
part('R2','Device:R','47k',R6,{1:'+3V3',2:'RING_DET'},D(104,54),0,(20.85,26.66),0,'Ring pull-up')
part('R3','Device:R','330R',R6,{1:'HOOK',2:'HOOK_A'},D(110,54),0,(17.7,28.15),0,'Hook LED current')
part('R20','Device:R','47k',R6,{1:'TONE',2:'TN'},D(104,66),0,(23.65,18.85),90,'Ring tone level')
part('C20','Device:C','100nF 16V',C6,{1:'TN',2:'MP'},D(104,78),0,(25.3,18.85),90,'Ring tone coupling')
part('C21','Device:C','100nF 16V',C6,{1:'SA',2:'SENSE'},D(110,66),0,(26.95,18.85),90,'Busy-tone sensing')
part('R21','Device:R','100k',R6,{1:'+3V3',2:'SENSE'},D(110,78),0,(23.65,22.1),90,'Busy-tone bias')
part('R22','Device:R','100k',R6,{1:'SENSE',2:'GND'},D(110,90),0,(25.3,22.1),90,'Busy-tone bias')
part('R19','Device:R','1k',R6,{1:'LED',2:'LED_A'},D(98,78),0,(20.85,28.15),0,'LED current')
part('D4','Device:LED','GREEN','LED_SMD:LED_0603_1608Metric',{1:'GND',2:'LED_A'},D(98,90),90,(26.95,22.1),90,'Status LED')
part('SW1','Switch:SW_Push','PAIR / TAKE LINE','Button_Switch_SMD:SW_SPST_B3U-1000P',{1:'BTN',2:'GND'},D(84,90),0,(30.3,21.3),90,'User button','B3U-1000P or equal')
part('C8','Device:C','100nF 16V',C6,{1:'+3V3',2:'GND'},D(80,78),0,(20.92,24.9),0,'Controller supply')
part('C16','Device:C','10uF 10V',C8,{1:'+3V3',2:'GND'},D(47,60),0,(17.65,24.9),0,'Module supply')
part('C17','Device:C','100nF 16V',C6,{1:'+3V3',2:'GND'},D(53,60),0,(17.7,26.66),0,'Module supply')
part('C14','Device:C','10uF 10V',C8,{1:'+5V',2:'GND'},D(138,72),0,(21.85,14.15),90,'LDO input')
part('C15','Device:C','10uF 10V',C8,{1:'+3V3',2:'GND'},D(144,72),0,(17.95,17.35),0,'LDO output')
part('R17','Device:R','5.1k',R6,{1:'CC1',2:'GND'},D(150,72),0,(21.2,17.1),0,'USB-C sink')
part('R18','Device:R','5.1k',R6,{1:'CC2',2:'GND'},D(156,72),0,(21.2,18.6),0,'USB-C sink')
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

ANT=(0,0,18.0,5.0)   # no copper near the module antenna
GNDPOLY=[(.3,5.1),(22.9,5.1),(22.9,3.0),(BW-.3,3.0),(BW-.3,ISO[0]-.4),(.3,ISO[0]-.4)]
