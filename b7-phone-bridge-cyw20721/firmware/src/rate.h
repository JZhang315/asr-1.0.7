/* 8 kHz <-> 16 kHz (mSBC) with a FIR filter: 0 to 3.4 kHz passes. Pure C, tested on a PC. */
#ifndef RATE_H
#define RATE_H
#define RATE_TAPS   64

typedef struct { float h[2 * RATE_TAPS]; int pos; } rate_down_t;
typedef struct { float h[RATE_TAPS]; int pos; } rate_up_t;

void  rate_init(void);                                  /* makes the filter table */
float rate_down2(rate_down_t *s, float a, float b);     /* 2 samples at 16 kHz -> 1 at 8 kHz */
void  rate_up2(rate_up_t *s, float in, float *out2);
#endif
