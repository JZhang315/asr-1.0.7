/* Settings of the portable part. Pins, converter gains, names: in the chip part. */
#ifndef B7_CONFIG_H
#define B7_CONFIG_H

/* Watches */
#ifndef MAX_B7
#define MAX_B7              4               /* 1 to 7: watches that are saved, stay connected and ring together */
#endif

/* Levels. Set on real hardware: see README, "Set the levels" */
#define LINE_RX_DIG_DB      6.0f            /* line -> watch, after the echo canceller */

/* Caller number */
#define CID_KEEP_MS         8000            /* a number that arrives before the first ring is used if the ring comes within this time */

/* Has the called person answered? See progress.h */
#define ANSWER_BY_VOICE     1               /* 1 = also use "ring-back tone stopped" and voice. 0 = only the polarity signal and the time limit */
#define ANSWER_UNKNOWN_S    30              /* no tone, no voice, no signal at all: after this time the call counts as answered */

/* Battery: one 3.7 V lithium cell. Charging is not done here */
#define BAT_START_MV        3400            /* Bluetooth starts only above this (with USB: always) */
#define BAT_LOW_MV          3500            /* the light warns with two short flashes */
#define BAT_EMPTY_MV        3300            /* the board switches off */

#endif
