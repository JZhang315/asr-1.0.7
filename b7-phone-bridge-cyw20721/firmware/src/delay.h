/* Finds how long our own voice needs from the converter to the line and back (buffers of the chip, 0 to 64 ms), so that a short echo
   canceller is enough. Correlation of both signals, spread over time to save processor load. Pure C, tested on a PC. 8 kHz. */
#ifndef DELAY_H
#define DELAY_H
#include <stdint.h>
#include <stdbool.h>
#define DLY_LAGS    512
#define DLY_GROUPS  8
typedef struct
{
    float x[2 * DLY_LAGS];      /* what we sent, newest first; written twice */
    float c[DLY_LAGS];
    int   pos, group, active, tries;
    float xo, yo, env;
    bool  found;
    int   lag;                  /* samples; valid when found */
} delay_t_;
void dly_init(delay_t_ *d);
bool dly_feed(delay_t_ *d, float far, float near);      /* true = lag is new */
#endif
