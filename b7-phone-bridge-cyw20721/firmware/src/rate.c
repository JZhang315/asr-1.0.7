#include "rate.h"
#include <math.h>
#include <stdbool.h>

static float tab[RATE_TAPS];

static float bessel0(float x)
{
    float s = 1, t = 1;
    for (int k = 1; k < 25; k++)
    {
        t *= (x / (2 * k)) * (x / (2 * k));
        s += t;
    }
    return s;
}

void rate_init(void)            /* low-pass 4 kHz at 16 kHz, Kaiser window; sum of all taps = 1 */
{
    static bool ready;
    float sum = 0;
    if (ready) return;
    for (int i = 0; i < RATE_TAPS; i++)
    {
        float t = i - (RATE_TAPS - 1) / 2.0f, r = 2.0f * i / (RATE_TAPS - 1) - 1.0f;
        tab[i] = sinf(1.57079633f * t) / (3.14159265f * t) * bessel0(6.0f * sqrtf(1 - r * r));      /* t is never 0 */
        sum += tab[i];
    }
    for (int i = 0; i < RATE_TAPS; i++) tab[i] /= sum;
    ready = true;
}

/* histories are written twice, so the newest n samples are always in one piece; index 0 = newest */
static const float *push(float *h, int *pos, int n, float x)
{
    int p = *pos ? *pos - 1 : n - 1;
    *pos = p;
    h[p] = h[p + n] = x;
    return h + p;
}

float rate_down2(rate_down_t *s, float a, float b)
{
    const float *h;
    float y = 0;
    push(s->h, &s->pos, RATE_TAPS, a);
    h = push(s->h, &s->pos, RATE_TAPS, b);
    for (int k = 0; k < RATE_TAPS; k++) y += h[k] * tab[k];
    return y;
}

void rate_up2(rate_up_t *s, float in, float *out2)
{
    const float *h = push(s->h, &s->pos, RATE_TAPS / 2, in);
    for (int p = 0; p < 2; p++)
    {
        float y = 0;
        for (int k = 0; k < RATE_TAPS / 2; k++) y += h[k] * tab[2 * k + p];
        out2[p] = 2 * y;
    }
}
