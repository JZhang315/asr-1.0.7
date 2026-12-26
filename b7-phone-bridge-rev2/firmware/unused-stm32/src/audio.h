/* Voice path between the converters (64 kHz) and Bluetooth (8 or 16 kHz). Pure C, tested on a PC.

   Converter side: audio_block() every 5 ms, called from an interrupt.
     on-hook:  caller number receiver
     off-hook: echo canceller, tones, dialling, limiter (line_dsp.c), and the rings to and from Bluetooth
   Bluetooth side: audio_bt_in() and audio_bt_out(), called from the main loop. */
#ifndef AUDIO_H
#define AUDIO_H
#include <stdint.h>
#include <stdbool.h>
#include "caller_id.h"

#define AUDIO_RATE      64000
#define AUDIO_BLOCK     320             /* samples at 64 kHz = 5 ms */

void audio_init(void);
void audio_line(bool off_hook);         /* start / stop the voice path of the telephone line */
void audio_bt_start(int rate);          /* 8000 or 16000: the voice link is open */
void audio_bt_stop(void);

/* line_adc, cid_adc: 16 bit, 32768 = centre. dac_p, dac_n: 12 bit. */
void audio_block(const uint16_t *line_adc, const uint16_t *cid_adc, int step, uint16_t *dac_p, uint16_t *dac_n, int dac_step);
/* wanted correction of the sample clock in parts per million: + = faster. Keeps the rings half full. */
float audio_trim_ppm(void);

void audio_bt_in(const int16_t *pcm, int n);
void audio_bt_out(int16_t *pcm, int n);

void audio_dial(const char *digits);
bool audio_dialling(void);
int  audio_tone(void);                  /* ld_tone_t */
/* The last 40 ms block from the line. Returns false if there is no new one. */
bool audio_level(bool *tone, float *db, float *far_db);
cid_kind_t audio_caller(char *number);
void audio_stats(uint32_t *underruns, uint32_t *overruns, int *fill_ms);
#endif
