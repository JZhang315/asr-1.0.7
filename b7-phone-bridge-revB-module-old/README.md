# Wired telephone line to HUAWEI TalkBand B7 - Rev B (no Wi-Fi)

Board: 32 x 58 mm, 2 layers, parts on one side, USB-C 5 V supply. Not yet built or tested on hardware.

    Phone line (RJ11) - protection - hook switch K1 - bridge - T1 isolation - hybrid - FSC-BT1036C module - Bluetooth - B7
                                                              CH32V003 controller: ring, hook, button, tones (UART to module)

Connect J1 in parallel with the wired telephone, using a normal line splitter.

## Files
- `schematic.pdf`, `assembly-top.pdf` - for reading
- `kicad/` - editable KiCad 7 project
- `manufacturing/gerber.zip`, `bom.csv`, `placement.csv` - for the PCB factory (check part rotations in their preview)
- `sim/` - ngspice line simulation and results
- `tools/build.sh` - regenerates and re-checks everything from `tools/design.py`

## Ask Feasycom BEFORE ordering boards
1. Does the FSC-BT1036C standard firmware support AT+PROFILE HFP-AG and AT+AUDROUTE=2 with the analog MIC_L / SPK_L pins?
   (Their manual says some route modes need a specific firmware version.)
2. In HFP-AG mode, how is an incoming call signalled to the headset?
3. When the user presses answer / hang up on the headset, which UART event does the module send?

## Module commands (from the FSC-BT1036 AT manual 6.2; 115200 baud, 8N1)
- `AT+PROFILE=83`  enable HFP source (audio gateway), A2DP source, SPP, GATT
- `AT+SCAN`, then `AT+HFPCONN=<B7 address>`  find and connect the B7
- `AT+AUDROUTE=2`  voice call between module and headset 1;  `AT+AUDROUTE=0`  stop

## Controller pins (CH32V003F4U6; firmware is NOT included)
| Function | Pin | Note |
|---|---|---|
| Ring detect | PC1 | low pulses while ringing |
| Hook switch | PC2 | high = answer / line in use |
| Module UART | PD5 TX, PD6 RX | |
| Ring tone to B7 | PD2 (T1CH1) | PWM; set to input when idle |
| Busy-tone sensing | PC4 (ADC A2) | biased at 1.65 V |
| Button | PC6 | to GND, enable pull-up |
| LED | PC7 | high = on |
| J3 pads 1..6 | - | 3V3, GND, SWIO, BT_TX, BT_RX, NRST. Hold NRST low to talk to the module directly |

## Bring-up order
1. USB only, no phone line: check 3.3 V, program the controller.
2. Hold NRST low, use a USB-serial adapter on J3, connect the B7 and test two-way audio.
3. Bench supply 48 V through 1 kohm (3 W) on J1: hook on, expect about 7-10 V at J1.
4. Only then connect the real phone line.

## Safety
The area below the "ISOLATION" mark carries 48 V DC and about 75-90 V AC when ringing. Do not touch it while connected.
T1 must be a transformer with rated isolation (1500 Vrms or more). Cheap bifilar EI14 types are not safe here.
Connecting home-made equipment to a public phone line may need approval in your country.
