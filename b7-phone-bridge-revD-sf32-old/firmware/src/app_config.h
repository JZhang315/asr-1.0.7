/* Everything you may want to change is here. */
#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#define APP_BT_NAME         "Phone Line"

/* Pins of the SF32LB52BU36, see the schematic */
#define PIN_RING            16      /* PA16: low pulses while the line rings */
#define PIN_HOOK            20      /* PA20: high = take the line (pulled low by the chip at reset) */
#define PIN_LED             5       /* PA05: high = on */
#define PIN_KEY             4       /* PA04: low = pressed */

/* Levels. Set on real hardware: see README, "Set the levels" */
#define LINE_RX_GAIN_DB     0       /* line -> headset before the echo canceller, -60..30: must not clip on our own voice */
#define LINE_RX_DIG_DB      6.0f    /* line -> headset after the echo canceller */
#define LINE_TX_VOLUME      13      /* headset -> line, 0..15 */

#define PAIR_TIME_S         60
#define RECONNECT_S         20

#endif
