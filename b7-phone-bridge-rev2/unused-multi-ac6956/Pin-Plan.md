# Pin plan - B7 Phone Bridge Rev 2 (circuit and firmware both follow this file)

Main chips: 2 to 4 pieces of Jieli AC6956C8 (QFN32, 1 MB flash), all with the same program.
One chip can hold at most 2 watches (link tables in Jieli's library: lmp_acl_link[2], 2 gateway connections).

| Chip | Name | Role | Watches |
|---|---|---|---|
| U1 | A | master: phone line, call logic, caller number, dial tones, button, light, battery | 1-2 |
| U21 | B | radio and voice only | 3-4 |
| U22 | C | radio and voice only | 5-6 |
| U23 | D | radio and voice only | 7 (8) |

Fit U1 + U21 for 4 watches, all four for 7. If 2 links per chip do not work on real hardware, all four chips with 1 link each still give 4 watches.

| Pin | No. | Chip A | Chips B, C, D |
|---|---|---|---|
| MIC | 30 | voice from line | voice from line (same signal, own capacitor) |
| DACL / DACR | 2 / 3 | dial tones and voice to line, added in U5A | voice to line, added in U5A |
| PB10 (AMUX2L) | 6 | CID_IN: line listening while on-hook | not used |
| PA1 | 27 | RING_DET, low pulses, 47 k pull-up on the board | not used |
| PA10 | 25 | POL_DET, line polarity, 47 k pull-up on the board; only valid with HOOK=1 | not used |
| PA9 | 26 | HOOK, high = take the line | not used |
| PA0 | 28 | VA, 3.3 V supply of the voice amplifier (high drive) | not used |
| PC4 (UART2 TX) | 20 | BUS_DOWN: commands to B, C, D | BUS_UP: answers, drive only when asked, otherwise input |
| PC5 (UART2 RX) | 19 | BUS_UP, 10 k pull-up | BUS_DOWN |
| PC2 | 22 | LED, high = on | not used |
| PB1 | 14 | KEY, low = pressed, 8 s = chip reset | SAT_RST, low 8 s = chip reset |
| PB9 | 7 | SAT_RST, open drain, resets B, C, D | not used |
| PC3 / PB2 | 21 / 13 | ID0 / ID1, both open (pull-up) = A | ID0 / ID1 to ground: B = ID0, C = ID1, D = both |
| PB3 / PB0 | 12 / 15 | USB_SEL0 / USB_SEL1: which chip is on the USB socket; both low (pull-down) = A | not used |
| USBDP / USBDM | 24 / 23 | USB through switch U24 | USB through switch U24 |
| LDO_IN | 9 | 5 V: battery charger inside the chip | open |

Writing the program: a new board has chip A on USB. When A runs, it moves the USB socket to B, C, D one after the other.
