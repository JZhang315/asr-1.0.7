# Wired telephone line to 4 HUAWEI TalkBand B7 - CYW20721 Rev A

One Bluetooth chip (Infineon CYW20721), up to 4 watches, 3.7 V lithium battery, antenna connector, caller number, no transformer, no module, no Wi-Fi.
Board 32 x 59 mm, 2 layers, 1.6 mm, 118 parts on one side.

**Not yet built or tested on hardware.** The maker of the chip does not say how many Bluetooth Classic links it can hold.
The program is made for 4. Build 2 boards first and test 4 watches at the same time (`docs/Test-Plan.pdf`, chapter 4) before you build more.

    Phone line (RJ11) - protection - hook switch K1 - bridge - U6/U7 optocouplers - U5 op-amp - U2 ES8311 - U1 CYW20721 - antenna connector J3 - 4 x B7
    USB-C 5 V - D7 -> regulator U11 (3.3 V)      USB-C 5 V - charger U10 -> battery BT1 with protection U8 - Q2 -> regulator U11

U2 (ES8311) is only a voice converter: the CYW20721 in this package has no voice input. All Bluetooth and the whole program are in U1.

The board for one watch (Rev I, Jieli AC6956C4) is in the folder `../b7-phone-bridge`. It is a different, finished design.

## Use
| Action | Result |
|---|---|
| First start without saved watch, or hold the button 3 s (fast blink) and let go | searches 60 s for one more watch. Put one B7 in pairing mode near the board. Repeat for each watch |
| The same again while the board is searching | forgets all watches, then searches |
| Phone rings | all connected B7 ring. The first one that answers gets the call, the others stop ringing |
| Reject on one B7 | only this watch stops ringing |
| Hang up on the B7 with the call, or press the button | line is released. Also automatic at the busy tone |
| Press the button once while idle | moves a call from the wired phone to the watch that was used last (then put the handset down) |
| Redial on a B7 | calls the newest number: dialled or caller |
| Hold the button 6 s, USB unplugged | switches off. Press again, or plug in USB, to start |

Light: slow blink = no B7 connected, off = ready, on = call, fast = ringing or searching, two short flashes = battery low.

## Files
- `schematic.pdf`, `assembly-top.pdf`, `kicad/` - circuit and PCB (KiCad 7)
- `altium/` - the same circuit and PCB for Altium Designer (read `altium/README.md` first)
- `docs/` - datasheet, slides, user manual, hardware design, software manual, development environment, test plan, diagrams, datasheets of the parts
- `manufacturing/` - `gerber.zip`, `bom.csv`, `placement.csv` (check part rotations in the factory preview)
- `firmware/release/` - the finished program: `b7.hex` and the files for the writing tool
- `firmware/src/` - our program; `firmware/src/chip/` - the part for the CYW20721
- `firmware/tests/run.sh` - 494 checks on a PC; `tests/sim/` runs the complete program with simulated watches; `tests/flash.py` tests the writing script
- `evaluation/` - test programs and manuals of Infineon for the evaluation kit CYW920721M2EVK-02 (start with `evaluation/Evaluation-Guide.pdf`)
- `sim/` - circuit simulation; `tools/` - makes and checks circuit and PCB

## Build and write the program
Linux (Ubuntu 24.04), or Windows with WSL2. Full guide: `docs/Development-Environment.pdf`.

    sudo apt install git perl gcc-arm-none-eabi libnewlib-arm-none-eabi gcc
    cd firmware
    ./setup.sh          # once: downloads 40 MB of the Infineon SDK
    tests/run.sh        # tests on the PC
    ./build.sh          # makes release/b7.hex
    ./flash.sh          # writes the chip (Windows: flash.bat COM5)

- Writing needs a **3.3 V** serial cable on J4 (FTDI TTL-232R-3V3 or the same pin order). USB-C on the board is only for power.
- Touch the pads RST and GND together when the script asks, not earlier.
- Writing erases the saved watches: pair them again.
- **Two boards near each other need different Bluetooth addresses:** `BDADDR=20721B210FB9 ./build.sh`, another number for each board.
- Settings: `firmware/src/b7_config.h` and `firmware/src/chip/chip.h`.

## Battery
- One 3.7 V lithium cell, 500 to 1200 mAh, **with its own protection circuit**, plug JST PH 2.0 mm (BT1). It is not in the parts list.
- **Check plus and minus with a voltmeter first.** Plus goes to the + mark. Battery cables are not all wired the same way.
- After plugging in a battery for the first time, connect USB once. This wakes up the protection chip U8.
- Charging: about 200 mA (R65), stops at 4.10 V. It works only when the program runs.
- Charge only between 0 and 45 °C. Never connect +5 V to VBAT.

## Buy
- U1: CYW20721B2KUMLG, LCSC C5690543. In December 2026: 7.58 US dollars, only 25 pieces there. **Buy the chips before the boards.**
- U2: ES8311, LCSC C962342, 0.56 US dollars.
- U6, U7: gain rank B (130-260 %). C49, C50: only safety class X1/Y2 or better.
- Antenna for J3: 2.4 GHz, 50 ohm, plug U.FL / IPEX 1 / MHF1. IPEX 4 (MHF4) does not fit. It is not in the parts list.
- For the printed antenna move the 0 ohm resistor from R44 to R30. Never fit both.

## First start, in this order
1. Bench supply 3.8 V (limit 300 mA) on BT1, then USB, no phone line: check 3.3 V on C61. Write the program.
2. Connect the battery. Pair one B7, then the other three. All four must stay connected for 1 hour.
3. Bench supply 48 V through 1 kohm (3 W) on J1. Press the button: about 7-10 V at J1, and one B7 opens a call.
4. Only then connect the real phone line.

## Safety
The area below "ISOLATION" carries 48 V DC and about 75-90 V AC when ringing. Do not touch it while connected.
K1, U4, U6, U7, C49 and C50 are the safety barrier. K1, C49 and C50 have 1500 V isolation, the others 3750 V, so the whole board is a 1500 V design.
Connecting home-made equipment to a public phone line, and selling radio equipment, may need approval in your country.
