/* Sample rate changes with FIR filters. Pure C, tested on a PC. */
#ifndef RATE_H
#define RATE_H
#include <stdint.h>

#define RATE_TAPS_64    256             /* 8 kHz <-> 64 kHz: 0..3.5 kHz passes, more than 70 dB down from 4.6 kHz */
#define RATE_TAPS_16    64              /* 8 kHz <-> 16 kHz */

typedef struct { float h[2 * RATE_TAPS_64]; int pos; } dec64_t;
typedef struct { float h[2 * (RATE_TAPS_64 / 8)]; int pos; } int64_up_t;
typedef struct { float h[2 * RATE_TAPS_16]; int pos; } dec16_t;
typedef struct { float h[2 * (RATE_TAPS_16 / 2)]; int pos; } int16_up_t;

void  rate_init(void);                                          /* makes the filter tables */
float rate_down8(dec64_t *s, const float *in8);                 /* 8 samples at 64 kHz -> 1 at 8 kHz */
void  rate_up8(int64_up_t *s, float in, float *out8);           /* 1 -> 8 */
float rate_down2(dec16_t *s, float a, float b);                 /* 2 samples at 16 kHz -> 1 at 8 kHz */
void  rate_up2(int16_up_t *s, float in, float *out2);
#endif
