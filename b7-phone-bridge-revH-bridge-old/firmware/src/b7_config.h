/* Everything you may want to change is here. */
#ifndef B7_CONFIG_H
#define B7_CONFIG_H

#define BT_NAME             "Phone Line"

/* Pins of the AC6956C, see the schematic */
#define PIN_RING            IO_PORTA_01     /* low pulses while the line rings */
#define PIN_HOOK            IO_PORTA_09     /* high = take the line */
#define PIN_LED             IO_PORTC_04     /* high = on */
#define PIN_KEY             IO_PORTB_01     /* low = pressed; 8 s low also resets the chip (build.sh) */
#define PIN_VOICE_SUPPLY    IO_PORTA_00     /* high = 3.3 V for the voice amplifier U5 */

/* Levels. Set on real hardware: see README, "Set the levels" */
#define LINE_RX_GAIN        2               /* line -> chip input gain, 0..14: must not clip on our own voice */
#define LINE_RX_DIG_DB      6.0f            /* line -> headset after the echo canceller */
#define LINE_TX_GAIN        20              /* headset -> line, 0..30 */

/* Battery: one 3.7 V lithium cell. Use a cell of 500 to 1200 mAh, or change BAT_CHARGE_MA to 0.2 - 0.5 x the capacity */
#define BAT_CHARGE_MA       200             /* 20 to 320 in steps of 20 */
#define BAT_FULL            CHARGE_FULL_V_4068  /* always on USB: 4.07 V gives a long battery life. More time without USB: CHARGE_FULL_V_4202 */
#define BAT_FULL_MV         4068            /* must be the same voltage. Never above 4202 */
#define BAT_PRE_MA          60              /* below BAT_PRE_MV */
#define BAT_PRE_MV          3000
#define BAT_START_MV        3400            /* Bluetooth starts only above this (with USB: 100 mV less) */
#define BAT_LOW_MV          3500            /* the light warns with two short flashes */
#define BAT_EMPTY_MV        3300            /* the board switches off */
#define BAT_PRE_MAX_S       (2 * 3600)      /* longest time for the small current */
#define BAT_CHARGE_MAX_S    (12 * 3600)     /* longest time to get full */

#define PAIR_TIME_S         30
#define RECONNECT_S         20
#define NEAR_RSSI           (-60)           /* a headset that is not a TalkBand must be this close to pair */

#endif
