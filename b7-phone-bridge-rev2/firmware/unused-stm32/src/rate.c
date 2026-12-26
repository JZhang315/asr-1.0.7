#include "rate.h"
#include <math.h>
#include <stdbool.h>

static float h64[RATE_TAPS_64], h16[RATE_TAPS_16];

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

/* low-pass, Kaiser window; fc relative to the sample rate; sum of all taps = 1 */
static void design(float *h, int n, float fc, float beta)
{
    float sum = 0;
    for (int i = 0; i < n; i++)
    {
        float t = i - (n - 1) / 2.0f, r = 2.0f * i / (n - 1) - 1.0f;
        h[i] = sinf(6.28318531f * fc * t) / (3.14159265f * t) * bessel0(beta * sqrtf(1 - r * r));     /* n is even: t is never 0 */
        sum += h[i];
    }
    for (int i = 0; i < n; i++) h[i] /= sum;
}

void rate_init(void)
{
    static bool ready;
    if (ready) return;
    design(h64, RATE_TAPS_64, 4000.0f / 64000, 7.0f);
    design(h16, RATE_TAPS_16, 4000.0f / 16000, 6.0f);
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

float rate_down8(dec64_t *s, const float *in8)
{
    const float *h = s->h;
    float y = 0;
    for (int i = 0; i < 8; i++) h = push(s->h, &s->pos, RATE_TAPS_64, in8[i]);
    for (int k = 0; k < RATE_TAPS_64; k += 4) y += h[k] * h64[k] + h[k + 1] * h64[k + 1] + h[k + 2] * h64[k + 2] + h[k + 3] * h64[k + 3];
    return y;
}

void rate_up8(int64_up_t *s, float in, float *out8)
{
    const float *h = push(s->h, &s->pos, RATE_TAPS_64 / 8, in);
    for (int p = 0; p < 8; p++)
    {
        float y = 0;
        for (int k = 0; k < RATE_TAPS_64 / 8; k++) y += h[k] * h64[8 * k + p];
        out8[p] = 8 * y;
    }
}

float rate_down2(dec16_t *s, float a, float b)
{
    const float *h;
    float y = 0;
    push(s->h, &s->pos, RATE_TAPS_16, a);
    h = push(s->h, &s->pos, RATE_TAPS_16, b);
    for (int k = 0; k < RATE_TAPS_16; k++) y += h[k] * h16[k];
    return y;
}

void rate_up2(int16_up_t *s, float in, float *out2)
{
    const float *h = push(s->h, &s->pos, RATE_TAPS_16 / 2, in);
    for (int p = 0; p < 2; p++)
    {
        float y = 0;
        for (int k = 0; k < RATE_TAPS_16 / 2; k++) y += h[k] * h16[2 * k + p];
        out2[p] = 2 * y;
    }
}
