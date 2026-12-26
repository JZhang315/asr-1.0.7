/* Voice path between the converters and Bluetooth, and listening on the line while on-hook. Pure C, tested on a PC.
   The chip side calls these functions with 16 bit mono samples, 8 or 16 kHz (n even, any block length):
     voice_to_line()    watch -> line, just before the DAC, in place
     voice_from_line()  line (ADC) -> watch; ref = what the DAC played at the same time
     voice_on_hook()    line -> caller number receiver, 8 kHz, only while the line is not taken
   They may run in different tasks. The other functions belong to the main task (bridge.c). */
#ifndef VOICE_H
#define VOICE_H
#include <stdint.h>
#include <stdbool.h>
#include "caller_id.h"

void voice_init(void);
void voice_line(bool off_hook);         /* start of a call: everything new; end: listen for caller numbers */

void voice_to_line(int16_t *pcm, int n, int rate);
void voice_from_line(const int16_t *in, const int16_t *ref, int16_t *out, int n, int rate);
void voice_on_hook(const int16_t *pcm, int n);

void voice_dial(const char *digits);
bool voice_dialling(void);
int  voice_tone(void);                  /* ld_tone_t */
/* newest 40 ms block from the line; false = no new one */
bool voice_level(bool *tone, float *db, float *far_db);
int  voice_delay(void);                 /* measured delay of the voice path in samples (8 kHz), -1 = not known yet */
cid_kind_t voice_caller(char *number);  /* number: 24 bytes */
#endif
