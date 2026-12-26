# Pin plan - B7 Phone Bridge Rev 2 (fixed; circuit and firmware both follow this file)

U1 = TI CC2564CRVMR (Bluetooth controller, HCI over UART). U2 = STM32H523CEU6 (UFQFPN48, 250 MHz, 512 KB flash, 272 KB RAM), 3.3 V.
Between them U3 = SN74AVC4T245 level shifter (3.3 V <-> 1.8 V).

| STM32 pin | No. | Net | Direction | Meaning |
|---|---|---|---|---|
| PA0 USART2_CTS | 10 | BT_RTS | in | from CC2564C HCI_RTS (A32) |
| PA1 USART2_RTS | 11 | BT_CTS | out | to CC2564C HCI_CTS (A29) |
| PA2 USART2_TX | 12 | BT_RX | out | to CC2564C HCI_RX (A26) |
| PA3 USART2_RX | 13 | BT_TX | in | from CC2564C HCI_TX (A33) |
| PA4 DAC1_OUT1 | 14 | DACP | analog out | voice to line, positive half |
| PA5 DAC1_OUT2 | 15 | DACN | analog out | voice to line, negative half (mirror of DACP) |
| PA6 ADC INP3 | 16 | ADC_LINE | analog in | voice from line, only valid with HOOK=1 and VA_EN=1; centre 1.65 V |
| PA7 ADC INP7 | 17 | ADC_CID | analog in | line listening while on-hook (caller number, FSK or DTMF); centre 1.65 V; always powered |
| PB0 ADC INP9 | 18 | BAT_SENSE | analog in | battery voltage / 2 |
| PB1 | 19 | USB_SENSE | in | high = USB 5 V present (divided by 2) |
| PB2 LSCO | 20 | SLOWCLK_3V3 | out | 32.768 kHz to CC2564C SLOW_CLK (A25), divided to 1.8 V |
| PB10 | 21 | BT_EN | out | CC2564C nSHUTD (A6), divided to 1.8 V; low = off |
| PB12 | 25 | RING_DET | in | low pulses, 2 per ring cycle; 47 k pull-up on the board |
| PB13 | 26 | POL_DET | in | low = line polarity A, high = polarity B; only valid with HOOK=1; 47 k pull-up on the board. A change after dialling = the called person answered |
| PB14 | 27 | HOOK | out | high = take the line |
| PB15 | 28 | VA | out, high drive | supply of the voice amplifier (3.3 V, about 4 mA) |
| PA8 | 29 | LED | out | high = green LED on |
| PA9 USART1_TX | 30 | LOG_TX | out | debug log, test pad, 921600 baud |
| PA10 USART1_RX | 31 | LOG_RX | in | test pad |
| PA11 / PA12 | 32 / 33 | USB_DM / USB_DP | - | USB-C, used by the flash program in the ROM (DFU) |
| PA13 / PA14 | 34 / 37 | SWDIO / SWCLK | - | debug pads |
| PB8 and BOOT0 | 45 and 44 | KEY | in | button to 3.3 V, 10 k to ground: high = pressed. Held at reset = USB flash mode in ROM |
| PC14 / PC15 | 3 / 4 | LSE crystal 32.768 kHz | - | source of LSCO |
| PH0 / PH1 | 5 / 6 | HSE crystal 26 MHz | - | system clock, keeps the audio rate exact |

Power: USB 5 V or battery -> SYS -> 3.3 V regulator (U2, CC2564C VDD_IN, analog) -> 1.8 V regulator (CC2564C VDD_IO, level shifter B side).
Battery charging is done by hardware (charger chip); the firmware only measures the voltage.
"Off" must use Stop mode with wake-up on KEY (not Standby: leaving Standby reads BOOT0 again while the button is still pressed).
