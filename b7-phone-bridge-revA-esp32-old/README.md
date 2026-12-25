# Wired telephone line to HUAWEI TalkBand B7 - Rev A

Board: 32 x 58 mm, 2 layers, parts on one side, USB-C 5 V supply. Not yet built or tested on hardware.

    Phone line (RJ11) - protection - hook switch K1 - bridge - T1 isolation - hybrid - ES8311 codec - ESP32 - Bluetooth - B7

Connect J1 in parallel with the wired telephone, using a normal line splitter.
The board acts as the "mobile phone" (HFP Audio Gateway); the B7 is the headset.

## Files
- `schematic.pdf`, `assembly-top.pdf` - for reading
- `kicad/` - editable KiCad 7 project
- `manufacturing/gerber.zip`, `bom.csv`, `placement.csv` - for the PCB factory (check part rotations in their preview)
- `sim/` - ngspice line simulation and results
- `tools/build.sh` - regenerates and re-checks everything from `tools/design.py`

## Firmware pin map (ESP32-MINI-1; firmware is NOT included)
| Function | GPIO | Note |
|---|---|---|
| Ring detect | 4 | low pulses while ringing |
| Hook switch | 27 | high = answer / line in use |
| Button | 26 | to GND, enable internal pull-up |
| LED | 2 | high = on |
| I2C SDA / SCL | 21 / 22 | ES8311 address 0x18 |
| I2S MCLK / SCLK / LRCK | 0 / 19 / 18 | 8 kHz, 16 bit |
| I2S data to codec / from codec | 5 / 23 | |
| J3 pads 1..6 | - | 3V3, GND, TXD, RXD, EN, IO0 (hold IO0 low at reset to program) |

Firmware needs: ESP-IDF `hfp_ag`, SCO data path = HCI, call answer/end, ring cadence filter,
line echo canceller, busy-tone detection (to hang up), Wi-Fi off.

## Bring-up order
1. USB only, no phone line: check 3.3 V, program, check I2C address 0x18.
2. Pair the B7 and test two-way audio.
3. Bench supply 48 V through 1 kohm (3 W) on J1: hook on, expect about 7-10 V at J1.
4. Only then connect the real phone line.

## Safety
The area below the "ISOLATION" mark carries 48 V DC and about 75-90 V AC when ringing. Do not touch it while connected.
T1 must be a transformer with rated isolation (1500 Vrms or more). Cheap bifilar EI14 types are not safe here.
Connecting home-made equipment to a public phone line may need approval in your country.
