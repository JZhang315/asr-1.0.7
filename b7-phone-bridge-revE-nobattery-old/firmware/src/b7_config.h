/* Everything you may want to change is here. */
#ifndef B7_CONFIG_H
#define B7_CONFIG_H

#define BT_NAME             "Phone Line"

/* Pins of the AC6956C, see the schematic */
#define PIN_RING            IO_PORTA_01     /* low pulses while the line rings */
#define PIN_HOOK            IO_PORTA_09     /* high = take the line */
#define PIN_LED             IO_PORTC_04     /* high = on */
#define PIN_KEY             IO_PORTC_03     /* low = pressed */

/* Levels. Set on real hardware: see README, "Set the levels" */
#define LINE_RX_GAIN        2               /* line -> chip input gain, 0..14: must not clip on our own voice */
#define LINE_RX_DIG_DB      6.0f            /* line -> headset after the echo canceller */
#define LINE_TX_GAIN        20              /* headset -> line, 0..30 */

#define PAIR_TIME_S         30
#define RECONNECT_S         20
#define NEAR_RSSI           (-60)           /* a headset that is not a TalkBand must be this close to pair */

#endif
