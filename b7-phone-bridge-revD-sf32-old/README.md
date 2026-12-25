# Wired telephone line to HUAWEI TalkBand B7 - Rev D (bare Bluetooth chip, no transformer, no module, no Wi-Fi)

Board 32 x 51 mm, 2 layers, 1.6 mm, parts on one side, USB-C 5 V. **Not yet built or tested on hardware.**

    Phone line (RJ11) - protection - hook switch K1 - bridge - U6/U7 optocouplers - U5 op-amp - U1 SF32LB52BU36 - printed antenna - B7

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

## How the voice crosses without a transformer
U6 and U7 are optocouplers: the voice crosses as light, so the phone line and USB stay separated.
- To the line: U5A drives the LED of U6 with 2.5 mA plus the voice; its transistor changes the line current. C5 + R40 give the line its 600 ohm.
- From the line: R41 sends the line voltage as current through the LED of U7; U5B amplifies it.
- Our own voice comes back at nearly full strength, so the software echo canceller is essential.
- U6 and U7 must be gain rank B (130-260 %): EL357N(B)(TA)-G or LTV-357T-B.

## Files
- `schematic.pdf`, `assembly-top.pdf`, `kicad/` - circuit and PCB (KiCad 7)
- `manufacturing/` - `gerber.zip`, `bom.csv`, `placement.csv` (check part rotations in the factory preview)
- `firmware/release/` - ready-to-flash files and `flash.sh`
- `firmware/src/` - source: `main.c` Bluetooth, `phone_fsm.c` call logic, `line_dsp.c` echo canceller and tones, `audio_glue.c` audio path, `app_config.h` settings
- `firmware/tests/run.sh` - 51 tests that run on a PC; `sweep_echo.c` measures the echo canceller on random lines
- `firmware/build.sh` - rebuild with SiFli-SDK v2.5.0 (https://github.com/OpenSiFli/SiFli-SDK, with submodules)
- `sim/` - circuit simulation; `tools/build.sh` - regenerates and checks the PCB

## First start, in this order
1. USB only, no phone line: check 3.3 V, then `firmware/release/flash.sh <port>`.
2. Pair the B7 (LED goes off when connected).
3. Bench supply 48 V through 1 kohm (3 W) on J1. Press the button: about 7-10 V at J1, and the B7 opens a call.
4. Only then connect the real phone line.

J3 pads: 1 3V3, 2 GND, 3 RXD, 4 TXD, 5 reset (PA34), 6 PA01 (crystal calibration). Serial log: 1000000 baud (SDK default).

## Set the levels
Needed on the first boards, because optocoupler gain varies by up to 2:1 from part to part. Make a test call, change these in
`firmware/src/app_config.h` and rebuild:
- `LINE_TX_VOLUME` (0-15): how loud the other person hears you. Too loud also makes echo and distortion worse.
- `LINE_RX_GAIN_DB`: input gain before the echo canceller. Lower it if your own loud voice makes the B7 crackle.
- `LINE_RX_DIG_DB`: loudness in the B7, after the echo canceller. Use this one if the B7 is only too quiet or too loud.

In the first 3-5 seconds of a call you may hear a little echo while the canceller learns the line.

## Antenna
R30 = 0 ohm, C44 and C45 stay empty. For production, have the antenna match measured and tuned with these three parts.
Keep metal and the USB cable away from the top edge.

## Safety
The area below "ISOLATION" carries 48 V DC and about 75-90 V AC when ringing. Do not touch it while connected.
K1, U4, U6 and U7 are the safety barrier. Use only the listed types or types with at least the same isolation rating, and keep the gap under them clean.
Connecting home-made equipment to a public phone line, and selling radio equipment, may need approval in your country.
