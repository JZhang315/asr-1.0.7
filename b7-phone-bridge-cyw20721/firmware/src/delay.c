#include "delay.h"
#include <string.h>
#include <math.h>

void dly_init(delay_t_ *d) { memset(d, 0, sizeof(*d)); }

static bool decide(delay_t_ *d)
{
    float peak = 0, sum = 0;
    int best = 0, n = 0;
    for (int k = 0; k < DLY_LAGS; k++) if (fabsf(d->c[k]) > peak) { peak = fabsf(d->c[k]); best = k; }
    for (int k = 0; k < DLY_LAGS; k++) if (k < best - 24 || k > best + 24) { sum += d->c[k] * d->c[k]; n++; }
    return d->lag = best, peak * peak > 30.0f * (sum / n + 1e-20f);
}

bool dly_feed(delay_t_ *d, float far, float near)
{
    float x = far - 0.9f * d->xo, y = near - 0.9f * d->yo;     /* flatten the spectrum: a sharper peak */
    d->xo = far;
    d->yo = near;
    d->pos = d->pos ? d->pos - 1 : DLY_LAGS - 1;
    d->x[d->pos] = d->x[d->pos + DLY_LAGS] = x;
    d->env += (fabsf(far) - d->env) * 0.002f;                   /* 64 ms: longer than any delay */
    if (d->found || d->env < 0.005f) return false;

    const float *h = &d->x[d->pos + d->group * (DLY_LAGS / DLY_GROUPS)];
    float *c = &d->c[d->group * (DLY_LAGS / DLY_GROUPS)];
    for (int k = 0; k < DLY_LAGS / DLY_GROUPS; k += 4)
    {
        c[k]     += y * h[k];
        c[k + 1] += y * h[k + 1];
        c[k + 2] += y * h[k + 2];
        c[k + 3] += y * h[k + 3];
    }
    d->group = (d->group + 1) % DLY_GROUPS;
    if (++d->active < 6000) return false;                       /* 0.75 s of voice */
    d->active = 3000;
    if (decide(d)) return d->found = true;
    if (++d->tries < 20) return false;                          /* the echo is weak or both talk: forget half and go on */
    for (int k = 0; k < DLY_LAGS; k++) d->c[k] *= 0.5f;
    d->tries = 0;
    return false;
}
