#ifndef B7_AUDIO_H
#define B7_AUDIO_H
#include <stdint.h>
#include <stdbool.h>
void b7_voice_start(void);
void b7_voice_stop(void);
void b7_voice_dial(const char *digits);
int  b7_voice_tone(void);       /* ld_tone_t */
void b7_voice_to_line(int16_t *pcm, int n);
void b7_voice_from_line(const int16_t *in, const int16_t *ref, int16_t *out, int n);
#endif
