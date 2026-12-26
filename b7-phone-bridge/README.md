# Wired telephone line to HUAWEI TalkBand B7 - Rev I (Jieli AC6956C4 chip, 3.7 V lithium battery, antenna connector, caller number, no transformer, no module, no Wi-Fi)

Board 32 x 50 mm, 2 layers, 1.6 mm, 85 parts on one side, 3.7 V lithium battery, charged over USB-C. **Not yet built or tested on hardware.**

    Phone line (RJ11) - protection - hook switch K1 - bridge - U6/U7 optocouplers - U5 op-amp - U1 AC6956C4 - antenna connector J3 - external antenna - B7
    USB-C 5 V - R42/C47 - charger inside U1 - VBAT - battery BT1 with protection U8

Connect J1 in parallel with the wired telephone, using a normal line splitter.

## Use
| Action | Result |
|---|---|
| First power-on, or hold the button 3 s (fast blink) and let go | LED blinks fast: searches 30 s. Put the B7 in pairing mode near the board, other headsets off |
| Phone rings | B7 rings. Answer or reject on the B7, or press the button to answer |
| Hang up on the B7, or press the button | Line is released. Also automatic when the other side hangs up (busy tone) |
| Press the button once while idle | Moves a call from the wired phone to the B7 (then put the handset down) |
| Redial on the B7 (double press of its side button), or press the button on the board twice | Calls the newest remembered number |
| Tap a number in the call log or contacts of the B7 | The board dials it, if the B7 sends it over Bluetooth |
| Hold the button 6 s (LED goes off), USB unplugged | Switches off. Press again, or plug in USB, to start |
| Hold the button 8 s or longer | Hardware reset, if the software hangs |
| Hold the button while plugging in USB | Flash mode |

LED: slow blink = B7 not connected, off = ready, on = call, fast = ringing or pairing, two short flashes = battery low, one flash per second = waiting for the battery. 

## Caller number
- The board reads the number from the telephone line and sends it to the B7. Your telephone company must send it ("caller ID").
- It understands FSK (Bell 202 and V.23) and DTMF. No setting for the country is needed.
- The B7 rings when the number is there, at the latest with the second ring. After three calls without a number it rings at once.
- C49 and C50 are safety capacitors across the isolation gap: use only class X1/Y2 or better.
- Settings: `CID_...` in `firmware/src/b7_config.h`.

## Remembered numbers
- The board remembers the last 10 numbers: callers and numbers that the B7 dialled. They stay without power.
- Numbers dialled on the wired telephone are not remembered: the board cannot hear them reliably.
- If calling back fails because a digit is missing at the front, set `CALLBACK_PREFIX` in `b7_config.h` (USA often "1", China other city "0"). Behind an office exchange set `LINE_PREFIX`.
- The line must accept tone dialling.

## Battery
- One 3.7 V lithium cell, 500 to 1200 mAh, **with its own protection circuit**, plug JST PH 2.0 mm (BT1). It is not in the parts list.
- **Check plus and minus with a voltmeter first.** Plus goes to the + mark. Battery cables are not all wired the same way.
- After plugging in a battery for the first time, connect USB once. This wakes up the protection chip U8.
- The chip charges with 200 mA up to 4.07 V. USB can stay connected all the time. Settings: `BAT_...` in `firmware/src/b7_config.h`.
- Charge only between 0 and 45 °C; the board does not measure the temperature. Keep the battery away from the antenna and from the telephone line side.
- The board was designed to be used with a battery connected. USB alone may work, but this was not checked.
- Never connect +5 V to VBAT (as D5 did in Rev E): the battery would charge without control.

## How the voice crosses without a transformer
U6 and U7 are optocouplers: the voice crosses as light, so the phone line and USB stay separated.
- To the line: U5A drives the LED of U6 with 2.3 mA plus the voice; its transistor changes the line current. C5 + R40 give the line its 600 ohm.
- From the line: R41 sends the line voltage as current through the LED of U7; U5B amplifies it.
- Separating the two directions: R45 measures the voice we send, R46 and C48 subtract it at the LED of U7. Separation over 40 dB on a 600 ohm line, 9 to 15 dB on other lines (simulation). The software echo canceller removes the rest. R40, R41, R45, R46 must be 1 % parts.
- U6 and U7 must be gain rank B (130-260 %): EL357N(B)(TA)-G or LTV-357T-B.

## Files
- `schematic.pdf`, `assembly-top.pdf`, `kicad/` - circuit and PCB (KiCad 7)
- `docs/` - datasheet, slides, user manual, hardware design, software manual, test plan, diagrams, datasheets of the parts (start with `docs/README.md`)
- `altium/` - the same circuit and PCB for Altium Designer (read `altium/README.md` first)
- `manufacturing/` - `gerber.zip`, `bom.csv`, `placement.csv` (check part rotations in the factory preview)
- `firmware/release/` - `b7.fw` (for the Jieli PC tool / factory programmer), `b7.ufw` (update file)
- `firmware/src/` - source: `b7_app.c` Bluetooth and pins, `phone_fsm.c` call logic, `battery.c` charging and low battery, `cid.c` caller number, `numbers.c` remembered numbers, `line_dsp.c` echo canceller and tones, `b7_audio.c` audio path, `b7_config.h` settings
- `firmware/sdk/b7.patch` - the small changes to the Jieli SDK
- `firmware/tests/run.sh` - 126 tests that run on a PC; `sweep_echo.c` measures the echo canceller on random lines
- `sim/` - circuit simulation; `tools/build.sh` - regenerates and checks the PCB

## Development environment
Linux (Ubuntu 24.04), or Windows with WSL2. Full guide: `docs/Development-Environment.pdf`.

    cd firmware
    ./setup.sh          # once: installs the Jieli SDK, the compiler and the packing tools into firmware/dev-env
    tests/run.sh        # 126 tests on the PC
    ./build.sh          # make the files in release/
    ./flash.sh          # make the files and write the chip over USB-C
    ./flash.sh debug    # the same with a log on USB D+; ./log.sh shows it

Or open this folder in VS Code: Ctrl+Shift+B builds, Terminal > Run Task shows all other steps, F5 debugs the PC tests.

- The board must be connected to the computer that runs `flash.sh`. Connect the battery first. Unplug the telephone line.
- A new, empty chip goes into USB flash mode by itself when it gets power.
- Later: hold the button, plug in USB, keep holding for 2 s.
- If the software is broken and the button does not work, Jieli's "forced download" USB tool is needed. Unplug USB and battery first.

The program needs 344 KB of the 512 KB flash. The rest is storage for saved data; about 120 KB of it can be used for more code.

## First start, in this order
1. Bench supply 3.8 V (limit 300 mA) on BT1, then USB, no phone line: check 3.3 V on C31 and 1.3 V on C32, then flash.
2. Connect the battery and pair the B7 (LED goes off when connected).
3. Bench supply 48 V through 1 kohm (3 W) on J1. Press the button: about 7-10 V at J1, and the B7 opens a call.
4. Only then connect the real phone line.

## Check before you order
- The values of C14, C30, C31, C32, C33 (chip supply capacitors) are normal values for this kind of chip. The datasheet does not
  give them. Compare them with the Jieli AC6956C reference circuit (ask Jieli or the seller) before a big order.
- XB5353A (U8): the datasheet used is revision 0.1. Compare it with the datasheet of the seller.

## Set the levels
Needed on the first boards, because optocoupler gain varies by up to 2:1 from part to part, and the chip datasheet does not give
the input range. Make a test call, change these in `firmware/src/b7_config.h` and rebuild:
- `LINE_TX_GAIN` (0-30): how loud the other person hears you. Too loud also makes echo and distortion worse.
- `LINE_RX_GAIN` (0-14): input gain before the echo canceller. Lower it if your own loud voice makes the B7 crackle.
- `LINE_RX_DIG_DB`: loudness in the B7, after the echo canceller. Use this one if the B7 is only too quiet or too loud.

In the first 3-5 seconds of a call you may hear a little echo while the canceller learns the line.

## Antenna
| Choice | R44 | R30 |
|---|---|---|
| External antenna at the SMD connector J3 (as in the parts list) | 0 ohm | empty |
| Printed antenna on the board | empty | 0 ohm |

- Fit only one of the two resistors, never both.
- Antenna for J3: 2.4 GHz, 50 ohm, cable with U.FL / IPEX 1 / MHF1 plug. IPEX 4 (MHF4) does not fit. It is not in the parts list.
- With R44 fitted and no antenna at J3, the range is very short.
- C44 and C45 stay empty (tuning). For production, have the antenna measured and tuned.
- Printed antenna: keep metal and the USB cable away from the top edge.

## Safety
The area below "ISOLATION" carries 48 V DC and about 75-90 V AC when ringing. Do not touch it while connected.
K1, U4, U6, U7, C49 and C50 are the safety barrier. K1, C49 and C50 have 1500 V isolation, the others 3750 V, so the whole board is a 1500 V design. Use only the listed types or types with at least the same isolation rating, and keep the gap under them clean.
Connecting home-made equipment to a public phone line, and selling radio equipment, may need approval in your country.
