/* Chip part (CYW20721): what the files in this folder give to each other. */
#ifndef CHIP_H
#define CHIP_H
#include <stdint.h>
#include <stdbool.h>
#include "phone_fsm.h"
#include "bridge.h"

#ifdef B7_LOG
#define LOG(...)    WICED_BT_TRACE(__VA_ARGS__)
#else
#define LOG(...)    do {} while (0)
#endif

/* ---- settings of the chip part ---- */
#define DEVICE_NAME         "Wired Telephone"
#define USE_MSBC            1           /* 1 = wide voice (mSBC) when the watch can do it, 0 = always CVSD */
#define CODEC_PGA           4           /* line -> watch: amplifier before the converter, 0..10 = 0..30 dB */
#define CODEC_ADC_VOLUME    0xBF        /* 0xBF = 0 dB, 0.5 dB per step */
#define CODEC_DAC_VOLUME    0xBF        /* watch -> line: 0xBF = 0 dB, 0.5 dB per step */
#define CHARGE_STOP_MV      4100        /* the board normally stays on USB: a little less than full is better for the battery */
#define CHARGE_START_MV     3980

/* codec.c */
bool codec_init(void);

/* audio.c */
void audio_init(void);                  /* after Bluetooth has started */
void audio_tick(void);                  /* every 10 ms */
void audio_sco(bool wanted);            /* true before the voice link opens, false after it has closed */
void audio_rate(int hz);                /* 8000 or 16000, before the voice link opens */

/* board.c */
void board_init(void);
void board_read(bridge_in_t *in);       /* every 10 ms */
void board_hook(bool off_hook);
void board_led(bool on);
void board_off(void);
void board_flash_mode(void);
void board_load(bridge_saved_t *s);
void board_save(const bridge_saved_t *s);

/* bt.c */
void bt_start(void);
void bt_tick(void);                     /* every 10 ms */
void bt_down(void);                     /* close all links (switch off) */
void bt_show(int w, ph_call_t c);
void bt_ring(int w, const char *number);
void bt_reply(int w, bool ok);
void bt_voice(int w, bool on);
void bt_pair(void);
void bt_forget_all(void);
void bt_battery(int level);
#endif
