# Wired telephone line to HUAWEI TalkBand B7 - Rev C (bare Bluetooth chip, no module, no Wi-Fi)

Board 32 x 58 mm, 2 layers, 1.6 mm, parts on one side, USB-C 5 V. **Not yet built or tested on hardware.**

    Phone line (RJ11) - protection - hook switch K1 - bridge - T1 isolation - U5 op-amp - U1 SF32LB52BU36 - printed antenna - B7

Connect J1 in parallel with the wired telephone, using a normal line splitter.

## Use
| Action | Result |
|---|---|
| First power-on, or hold the button 3 s | LED blinks fast: searches 60 s. Put the B7 in pairing mode near the board, other headsets off |
| Phone rings | B7 rings. Answer or reject on the B7, or press the button to answer |
| Hang up on the B7, or press the button | Line is released. Also automatic when the other side hangs up (busy tone) |
| Press the button while idle | Moves a call from the wired phone to the B7 (then put the handset down) |
| Redial / dial sent by the headset | Dials with tones |

LED: slow blink = B7 not connected, off = ready, on = call, fast = ringing or pairing. Caller ID is not shown.

## Files
- `schematic.pdf`, `assembly-top.pdf`, `kicad/` - circuit and PCB (KiCad 7)
- `manufacturing/` - `gerber.zip`, `bom.csv`, `placement.csv` (check part rotations in the factory preview)
- `firmware/release/` - ready-to-flash files and `flash.sh`
- `firmware/src/` - source: `main.c` Bluetooth, `phone_fsm.c` call logic, `line_dsp.c` echo canceller and tones, `audio_glue.c` audio path, `app_config.h` settings
- `firmware/tests/run.sh` - 51 tests that run on a PC
- `firmware/build.sh` - rebuild with SiFli-SDK v2.5.0 (https://github.com/OpenSiFli/SiFli-SDK, with submodules)
- `sim/` - circuit simulation; `tools/build.sh` - regenerates and checks the PCB

## First start, in this order
1. USB only, no phone line: check 3.3 V, then `firmware/release/flash.sh <port>`.
2. Pair the B7 (LED goes off when connected).
3. Bench supply 48 V through 1 kohm (3 W) on J1. Press the button: about 7-10 V at J1, and the B7 opens a call.
4. Only then connect the real phone line.

J3 pads: 1 3V3, 2 GND, 3 RXD, 4 TXD, 5 reset (PA34), 6 PA01 (crystal calibration). Serial log: 1000000 baud (SDK default).

## Set the levels
Make a test call. Change these in `firmware/src/app_config.h` and rebuild:
- B7 too quiet or distorted: `LINE_RX_GAIN_DB` (try steps of 3)
- Other person hears you too quietly or distorted: `LINE_TX_VOLUME` (0-15)

## Antenna
R30 = 0 ohm, C44 and C45 stay empty. For production, have the antenna match measured and tuned with these three parts.
Keep metal and the USB cable away from the top edge.

## Safety
The area below "ISOLATION" carries 48 V DC and about 75-90 V AC when ringing. Do not touch it while connected.
T1 must be a transformer with rated isolation (1500 Vrms or more). Cheap bifilar EI14 types are not safe here.
Connecting home-made equipment to a public phone line, and selling radio equipment, may need approval in your country.
