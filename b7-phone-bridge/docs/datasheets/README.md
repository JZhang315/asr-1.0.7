# Datasheets of the parts

| Part | Type | File |
|---|---|---|
| **Chips** | | |
| U1 | Jieli AC6956C4, Bluetooth chip | `U1_AC6956C.pdf` (Jieli, version 1.1, from LCSC). See the note below |
| U4 | LTV-354T, AC optocoupler | `U4_LTV-354T.pdf` (Lite-On). Isolation 3750 V |
| U5 | LMV358, op-amp | `U5_LMV358.pdf` (Texas Instruments) |
| U6, U7 | EL357N-B, optocoupler | `U6-U7_EL357N-G.pdf` (Everlight). Rank B: 130 to 260 % |
| U8 | XB5353A, battery protection | `U8_XB5353A.pdf` (XySemi, revision 0.1) |
| U9 | LMV321, op-amp | `U5_LMV358.pdf` (the same document of Texas Instruments) |
| K1 | AQY214S, solid-state relay | `K1_AQY214S.pdf` (Panasonic). Isolation 1500 V |
| **Diodes, transistor, fuse** | | |
| D1 | P3100SCLRP, surge protector | `D1_P3100SC.pdf` (Littelfuse) |
| D6 | BAV99DW, double diodes | `D6_BAV99DW.pdf` (Diodes Inc.) |
| D2 | SMF18A, clamp diode | `D2_SMF18A.pdf` (SMF series, one possible maker) |
| BR1 | MB6S, bridge | `BR1_MB6S.pdf` (onsemi) |
| Q1 | BCX56, transistor | `Q1_BCX56.pdf` (Diodes Inc. BCX5616Q, one possible maker) |
| RT1 | TRF250-120, resettable fuse | `RT1_TRF250.pdf` (Littelfuse, telecom series) |
| **Safety capacitors** | | |
| C49, C50 | GA352QR7GF471KW01L, 470 pF, X1/Y2 | `C49-C50_GA352.pdf` (Murata). Use only class X1/Y2 or better |
| **Connectors, button, crystal, antenna** | | |
| J1 | RJ11 socket | `J1_DS1133.pdf` (Connfly, DS1133 series) |
| J2 | USB-C socket TYPE-C-31-M-12 | `J2_TYPE-C-31-M-12.pdf` (HRO) |
| J3 | U.FL-R-SMT-1(10), antenna connector | `J3_U.FL.pdf` (Hirose, U.FL series, page 12) |
| BT1 | B2B-PH-K-S, battery socket | `BT1_JST-PH.pdf` (JST, PH series) |
| SW1 | B3U-1000P, button | `SW1_B3U.pdf` (Omron) |
| Y1 | 24 MHz crystal, 3.2 x 2.5 mm | `Y1_YSX321SL.pdf` (YXC, one possible maker). Order it with 12 pF |
| AE1 | printed antenna | `AE1_antenna_TI-SWRA117D.pdf` (Texas Instruments design note) |

Normal resistors, capacitors and the light D4 have no special datasheet: any maker with the same value and size is fine.

The files belong to their makers. Use them for this project; do not publish them again.
**U1:** the seller LCSC offers this file openly, but the file itself says "confidential, do not distribute". Keep it for your own use and do not give it to others.
