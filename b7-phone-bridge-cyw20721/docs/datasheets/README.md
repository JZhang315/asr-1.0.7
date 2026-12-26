# Datasheets of the parts

| Part | Type | File |
|---|---|---|
| **Chips** | | |
| U1 | CYW20721B2KUMLG, Bluetooth chip | `U1_CYW20721.pdf` (Infineon / Cypress). Our package: 40-pin QFN |
| U2 | ES8311, voice converter | `U2_ES8311.pdf` (Everest) |
| U4 | LTV-354T, AC optocoupler | `U4_LTV-354T.pdf` (Lite-On). Isolation 3750 V |
| U5 | LMV358, op-amp | `U5_LMV358.pdf` (Texas Instruments) |
| U6, U7 | EL357N-B, optocoupler | `U6-U7_EL357N-G.pdf` (Everlight). Rank B: 130 to 260 % |
| U8 | XB5353A, battery protection | `U8_XB5353A.pdf` (XySemi, revision 0.1) |
| U9 | LMV321, op-amp | `U5_LMV358.pdf` (the same document of Texas Instruments) |
| U10 | TP4054, battery charger | `U10_TP4054.pdf` (one possible maker, in Chinese) |
| U11 | ME6211C33M5G-N, 3.3 V regulator | `U11_ME6211.pdf` (Microne) |
| K1 | AQY214S, solid-state relay | `K1_AQY214S.pdf` (Panasonic). Isolation 1500 V |
| **Diodes, transistor, fuse** | | |
| D1 | P3100SCLRP, surge protector | `D1_P3100SC.pdf` (Littelfuse) |
| D6 | BAV99DW, double diodes | `D6_BAV99DW.pdf` (Diodes Inc.) |
| D2 | SMF18A, clamp diode | `D2_SMF18A.pdf` (SMF series, one possible maker) |
| BR1 | MB6S, bridge | `BR1_MB6S.pdf` (onsemi) |
| Q1 | BCX56, transistor | `Q1_BCX56.pdf` (Diodes Inc. BCX5616Q, one possible maker) |
| Q2 | AO3401A, transistor for the battery | `Q2_AO3401A.pdf` (Alpha & Omega) |
| D7 | B5819WS (SOD-323), Schottky diode | `D7_B5819WS.pdf` (MDD, one possible maker) |
| RT1 | TRF250-120, resettable fuse | `RT1_TRF250.pdf` (Littelfuse, telecom series) |
| **Safety capacitors** | | |
| C49, C50 | GA352QR7GF471KW01L, 470 pF, X1/Y2 | `C49-C50_GA352.pdf` (Murata). Use only class X1/Y2 or better |
| **Connectors, button, crystal, antenna** | | |
| J1 | RJ11 socket | `J1_DS1133.pdf` (Connfly, DS1133 series) |
| J2 | USB-C socket TYPE-C-31-M-12 | `J2_TYPE-C-31-M-12.pdf` (HRO) |
| J3 | U.FL-R-SMT-1(10), antenna connector | `J3_U.FL.pdf` (Hirose, U.FL series, page 12) |
| BT1 | B2B-PH-K-S, battery socket | `BT1_JST-PH.pdf` (JST, PH series) |
| SW1 | B3U-1000P, button | `SW1_B3U.pdf` (Omron) |
| Y1 | 24 MHz crystal, 3.2 x 2.5 mm | `Y1_YSX321SL.pdf` (YXC, one possible maker). Order it with **8 pF** load and 10 ppm |
| AE1 | printed antenna | `AE1_antenna_TI-SWRA117D.pdf` (Texas Instruments design note) |

Normal resistors and capacitors, the light D4, the coil L1 and the pin header J4 have no special datasheet: any maker with the same value and size is fine.

The files belong to their makers. Use them for this project; do not publish them again.
