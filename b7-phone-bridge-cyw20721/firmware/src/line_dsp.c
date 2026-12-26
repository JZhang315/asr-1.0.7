#include "line_dsp.h"
#include <string.h>
#include <math.h>

#define PI2 6.28318531f

void line_dsp_init(line_dsp_t *d)
{
    memset(d, 0, sizeof(*d));
    d->nlp_gain = d->out_gain = 1.0f;
    d->echo_ratio = 1.0f;
    d->min_now = d->min_old = 1.0f;
}

void line_dsp_echo_reset(line_dsp_t *d)
{
    memset(d->w, 0, sizeof(d->w));
    memset(d->b, 0, sizeof(d->b));
    memset(d->x, 0, sizeof(d->x));
    d->x_energy = d->p_near = d->p_w = d->p_b = d->resid = 0;
    d->blk = d->better = d->good = d->dt_run = d->dt_hang = 0;
    d->learned = false;
}

void line_dsp_set_gain(line_dsp_t *d, float db) { d->out_gain = powf(10.0f, db / 20.0f); }

static float limit(float v)          /* soft limiter: linear to 0.5, never above 0.75 */
{
    float a = fabsf(v);
    if (a > 0.5f) v = (v < 0 ? -1.0f : 1.0f) * (0.5f + 0.25f * (1.0f - 0.25f / (a - 0.25f)));
    return v;
}

static int16_t sat(float v)
{
    if (v > 32767.0f) return 32767;
    if (v < -32768.0f) return -32768;
    return (int16_t)lrintf(v);
}

/* ---------------------------------------------------------------- tones */

static float goertzel(const int16_t *s, int n, float f)
{
    float c = 2.0f * cosf(PI2 * f / LD_RATE), a = 0, b = 0;
    for (int i = 0; i < n; i++)
    {
        float t = s[i] + c * a - b;
        b = a;
        a = t;
    }
    return (a * a + b * b - c * a * b) * 2.0f / n;    /* equals signal energy for a pure tone */
}

static void tone_block(line_dsp_t *d)
{
    const int n = 320;                                /* 40 ms */
    float e = 1.0f, t = 0;
    static const float one[] = {400, 425, 440, 450, 480};
    float g[5];
    for (int i = 0; i < n; i++) e += (float)d->tb[i] * d->tb[i];
    if (e > n * 60.0f * 60.0f)                        /* ignore a quiet line */
    {
        for (int i = 0; i < 5; i++)
        {
            g[i] = goertzel(d->tb, n, one[i]);
            if (i != 2 && i != 4 && g[i] > t) t = g[i];
        }
        float us = g[4] + goertzel(d->tb, n, 620);              /* North America busy */
        float us_dial = goertzel(d->tb, n, 350) + g[2];
        float us_ring = g[2] + g[4], uk_ring = g[0] + g[3];     /* ring-back tone with two frequencies */
        if (us_ring > t) t = us_ring;
        if (uk_ring > t) t = uk_ring;
        if (us > t) t = us;
        if (us_dial > t) t = us_dial;
    }
    bool on = t > 0.75f * e;

    if (on == d->tone_on)
    {
        if (d->run < 100000) d->run++;
    }
    else
    {
        if (d->tone_on) d->last_on = d->run;
        else            d->last_off = d->run;
        if (on)   /* one full on+off cycle has finished */
        {
            int a = d->last_on, b = d->last_off;
            /* busy: 160-600 ms on, about the same off */
            bool ok = a >= 4 && a <= 15 && b >= 4 && b <= 15 && a - b <= 3 && b - a <= 3;
            d->cycles = ok ? d->cycles + 1 : 0;
            if (d->cycles >= 4) d->tone = LD_TONE_BUSY;
        }
        d->tone_on = on;
        d->run = 1;
    }
    d->blk_db = 10.0f * log10f(e / n / (32768.0f * 32768.0f) + 1e-10f);
    d->blk_far_db = 10.0f * log10f(d->far_e / n + 1e-10f);
    d->far_e = 0;
    d->blocks++;
    if (d->tone != LD_TONE_BUSY)
        d->tone = (d->tone_on && d->run >= 50) ? LD_TONE_CONTINUOUS : LD_TONE_NONE;   /* 2 s */
}

ld_tone_t line_dsp_tone(const line_dsp_t *d) { return d->tone; }

/* ---------------------------------------------------------------- line -> headset */

void line_dsp_from_line(line_dsp_t *d, int16_t *near, const int16_t *far, int n)
{
    for (int i = 0; i < n; i++)
    {
        /* far-end history */
        float x = far[i] * (1.0f / 32768), old;
        d->pos = d->pos ? d->pos - 1 : LD_LEC_TAPS - 1;
        old = d->x[d->pos];
        d->x[d->pos] = d->x[d->pos + LD_LEC_TAPS] = x;
        d->x_energy += x * x - old * old;
        if (d->pos == 0)      /* remove rounding drift once per turn */
        {
            float s = 0;
            for (int k = 0; k < LD_LEC_TAPS; k++) s += d->x[k] * d->x[k];
            d->x_energy = s;
        }
        if (d->x_energy < 0) d->x_energy = 0;
        float ax = fabsf(x);
        if (ax > d->far_peak_cur) d->far_peak_cur = ax;
        if (++d->far_peak_n >= 80)     /* 10 ms slots, 80 ms window */
        {
            d->far_peak[d->far_peak_i] = d->far_peak_cur;
            d->far_peak_i = (d->far_peak_i + 1) & 7;
            d->far_peak_cur = 0;
            d->far_peak_n = 0;
        }

        /* DC blocker, about 25 Hz */
        float in = near[i] * (1.0f / 32768);
        float y = in - d->dc_in_x + 0.98f * d->dc_in_y;
        d->dc_in_x = in;
        d->dc_in_y = y;

        const float *h = &d->x[d->pos];
        float est = 0, estb = 0;
        for (int k = 0; k < LD_LEC_TAPS; k += 4)
        {
            est  += d->w[k] * h[k] + d->w[k + 1] * h[k + 1] + d->w[k + 2] * h[k + 2] + d->w[k + 3] * h[k + 3];
            estb += d->b[k] * h[k] + d->b[k + 1] * h[k + 1] + d->b[k + 2] * h[k + 2] + d->b[k + 3] * h[k + 3];
        }
        float e = y - est, eb = y - estb;

        d->far_env  += (ax - d->far_env) * 0.01f;
        d->near_env += (fabsf(y) - d->near_env) * 0.01f;
        d->err_env  += (fabsf(e) - d->err_env) * 0.01f;

        /* Double talk (Geigel): the echo can be almost as loud as what we send, or nearly zero: this depends on how well
           the bridge circuit R45, R46 fits the telephone line. echo_ratio learns the real value, so anything clearly
           louder is the other person. */
        float pk = d->far_peak_cur;
        for (int k = 0; k < 8; k++) if (d->far_peak[k] > pk) pk = d->far_peak[k];
        float lim = fminf(d->min_now, d->min_old);
        if (fabsf(y) > 1.5f * fminf(d->echo_ratio, 2.0f * lim + 0.002f) * pk + 0.001f) d->dt_hang = 240;
        else if (d->dt_hang) d->dt_hang--;

        /* the learning filter never stops completely, so that it can repair a wrong working filter */
        if (d->x_energy > 1e-3f)
        {
            float mu = (d->dt_hang ? 0.04f : d->learned ? 0.25f : 0.5f) * eb / (d->x_energy + 1e-3f);
            for (int k = 0; k < LD_LEC_TAPS; k += 4)
            {
                d->b[k]     += mu * h[k];
                d->b[k + 1] += mu * h[k + 1];
                d->b[k + 2] += mu * h[k + 2];
                d->b[k + 3] += mu * h[k + 3];
            }
        }

        /* every 10 ms decide which filter is right */
        d->p_near += y * y;
        if (fabsf(y) > d->near_pk) d->near_pk = fabsf(y);
        d->p_w += e * e;
        d->p_b += eb * eb;
        if (++d->blk == 80)
        {
            bool far_on = d->far_env > 0.004f;
            /* The quietest 200 ms while the headset side talks show how loud the echo can be at most. The value is
               forgotten after 10 to 20 s of talking, in case the line has changed. */
            if (far_on && pk > 0.02f)
            {
                float r = d->near_pk / pk;
                if (r > d->win_max) d->win_max = r;
                if (++d->win_n >= 20)
                {
                    if (d->win_max < d->min_now) d->min_now = d->win_max;
                    d->win_max = 0;
                    d->win_n = 0;
                    if (++d->min_n >= 50)
                    {
                        d->min_old = d->min_now;
                        d->min_now = 1.0f;
                        d->min_n = 0;
                    }
                }
            }
            else d->win_max = d->win_n = 0;
            if (far_on && d->p_b < 0.7f * d->p_w)
            {
                d->better++;
                if ((d->better >= 3 && !d->dt_hang && d->p_b < 0.1f * d->p_near) || (d->better >= 20 && (!d->dt_hang || lim > 0.05f)))
                {
                    memcpy(d->w, d->b, sizeof(d->w));
                    if (d->better >= 20) d->better = 0;
                }
            }
            else
            {
                d->better = 0;
                if (d->p_b > 2.0f * d->p_w) memcpy(d->b, d->w, sizeof(d->b));
            }
            if (far_on && pk > 0.02f && d->p_w < 0.05f * d->p_near)      /* pure echo, well cancelled: learn its level */
            {
                float r = d->near_pk / pk;
                d->echo_ratio = r > d->echo_ratio ? r : d->echo_ratio * 0.995f;
                if (d->echo_ratio < 0.05f) d->echo_ratio = 0.05f;
            }
            if (far_on && d->p_near > 80 * 1e-6f)
            {
                /* The echo path of a phone line does not change during a call. Once it is learned, a sudden rise of the
                   remaining signal is the other person: stop learning for 200 ms. */
                float r = d->p_w / d->p_near;
                if (d->learned && r > 5.0f * d->resid + 0.005f)
                {
                    d->dt_hang = 1600;
                    if (++d->dt_run >= 1000)       /* 10 s without one clean block: the path did change, learn again */
                    {
                        d->learned = false;
                        d->good = d->dt_run = 0;
                    }
                }
                else if (r < 0.5f)
                {
                    d->dt_run = 0;
                    d->resid += (r - d->resid) * (d->good < 20 ? 0.2f : 0.03f);
                    if (d->good < 1000) d->good++;
                    if (d->good >= 200 && d->resid < 0.06f) d->learned = true;
                }
            }
            d->near_pk = 0;
            d->p_near = d->p_w = d->p_b = 0;
            d->blk = 0;
        }

        /* residual echo suppressor: only when the headset side talks alone */
        float target = (!d->dt_hang && d->far_env > 0.004f && d->err_env < 0.2f * d->near_env) ? 0.15f : 1.0f;
        d->nlp_gain += (target - d->nlp_gain) * (target > d->nlp_gain ? 0.02f : 0.002f);

        /* the tone detector listens before the suppressor */
        d->tb[d->tn++] = sat(e * 32768.0f);
        d->far_e += x * x;
        if (d->tn == 320)
        {
            tone_block(d);
            d->tn = 0;
        }
        near[i] = sat(limit(e * d->nlp_gain * d->out_gain) * 32768.0f);
    }
}

/* ---------------------------------------------------------------- headset -> line */

static int dtmf_index(char c)
{
    const char *keys = "123A456B789C*0#D", *p = c ? strchr(keys, c) : 0;
    return p ? (int)(p - keys) : -1;
}

bool line_dsp_dial(line_dsp_t *d, const char *digits)
{
    int n = 0;
    if (line_dsp_dialling(d)) return false;
    for (; *digits && n < (int)sizeof(d->dial); digits++)
        if (dtmf_index(*digits) >= 0) d->dial[n++] = *digits;
    d->dial_i = d->dial_t = 0;
    d->ph1 = d->ph2 = 0;
    d->dial_n = n;
    return n > 0;
}

bool line_dsp_dialling(const line_dsp_t *d) { return d->dial_i < d->dial_n; }

void line_dsp_to_line(line_dsp_t *d, int16_t *pcm, int n)
{
    static const float row[] = {697, 770, 852, 941}, col[] = {1209, 1336, 1477, 1633};
    for (int i = 0; i < n; i++)
    {
        float v;
        if (line_dsp_dialling(d))
        {
            int k = dtmf_index(d->dial[d->dial_i]);
            v = 0;
            if (d->dial_t < 800)      /* 100 ms tone, 100 ms gap */
            {
                v = 0.22f * sinf(d->ph1) + 0.28f * sinf(d->ph2);     /* high group +2 dB */
                d->ph1 += PI2 * row[k >> 2] / LD_RATE;
                d->ph2 += PI2 * col[k & 3] / LD_RATE;
                if (d->ph1 > PI2) d->ph1 -= PI2;
                if (d->ph2 > PI2) d->ph2 -= PI2;
            }
            if (++d->dial_t >= 1600)
            {
                d->dial_t = 0;
                d->dial_i++;
                d->ph1 = d->ph2 = 0;
            }
        }
        else
        {
            float in = pcm[i] * (1.0f / 32768);
            v = in - d->dc_out_x + 0.98f * d->dc_out_y;
            d->dc_out_x = in;
            d->dc_out_y = v;
            v = limit(v);            /* the line level must stay below the network maximum */
        }
        pcm[i] = sat(v * 32768.0f);
    }
}
