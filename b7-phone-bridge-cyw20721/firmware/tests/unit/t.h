#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include <stdbool.h>
static int fails, checks;
#define CHECK(c, ...) do { checks++; int ok_ = (c); printf("%s  ", ok_ ? "ok  " : "FAIL"); printf(__VA_ARGS__); printf("\n"); fails += !ok_; } while (0)
#define END(name) do { printf("== %s: %d checks, %d failed\n", name, checks, fails); return fails != 0; } while (0)
static unsigned seed = 1;
static inline float rnd(void) { seed = seed * 1103515245u + 12345u; return ((seed >> 16) & 0x7fff) / 16384.0f - 1.0f; }
static inline float gauss(void) { float s = 0; for (int i = 0; i < 12; i++) s += rnd(); return s * 0.5f; }    /* sigma 1 */
#define PI2f 6.2831853f
/* speech-like signal: coloured noise with syllables */
typedef struct { float a, b; int t; float ph, hz, rate; } sp_t;
static inline float speech(sp_t *s, float lvl)
{
    float n = rnd(); s->a = 0.85f * s->a + n; s->b = 0.5f * s->b + s->a - 0.9f * s->a * 0.5f; float hz = (s->hz ? s->hz : 140) * (1 + 0.12f * sinf(6.2832f * 0.9f * (s->rate + 1) * s->t / 8000.0f)); s->ph = fmodf(s->ph + 6.2832f * hz / 8000, 6.2831853f);
    float env = 0.5f + 0.5f * sinf(6.2832f * (3.3f + s->rate) * s->t / 8000.0f + 1.3f * sinf(6.2832f * 0.7f * s->t / 8000.0f)); s->t++;
    return lvl * env * env * (0.25f * s->b + 0.8f * sinf(s->ph) + 0.5f * sinf(3 * s->ph) + 0.3f * sinf(7 * s->ph));
}
static inline int16_t sat16(float v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)lrintf(v); }
