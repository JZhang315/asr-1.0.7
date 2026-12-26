#include "cid.h"
#include <string.h>
#include <math.h>

#define PI2     6.28318531f
#define BIT     (8000.0f / 1200.0f)         /* samples per bit */

void cid_init(cid_t *c)
{
    memset(c, 0, sizeof(*c));
    for (int i = 0; i < 80; i++) c->sine[i] = sinf(PI2 * i / 80);
    c->t = -1;
}

void cid_clear(cid_t *c)
{
    c->res = CID_NONE;
    c->num[0] = 0;
}

static void result(cid_t *c, const char *s, int n)
{
    int k = 0;
    char out[CID_MAX + 1];
    for (; n > 0; s++, n--)
    {
        char ch = *s & 0x7F;
        if (((ch >= '0' && ch <= '9') || ch == '*' || ch == '#' || (ch == '+' && !k)) && k < CID_MAX) out[k++] = ch;
    }
    out[k] = 0;
    if (!k && c->res == CID_NUMBER) return;
    c->res = k ? CID_NUMBER : CID_HIDDEN;
    memcpy(c->num, out, k + 1);
    c->age = 0;
}

/* ---------------------------------------------------------------- FSK message */

static void message(cid_t *c)
{
    uint8_t sum = 0;
    int end = c->len + 2;
    for (int i = 0; i <= end; i++) sum += c->msg[i];
    if (sum) return;                                                    /* damaged */
    if (c->msg[0] == 0x04)                                              /* 8 digits date and time, then the number */
    {
        if (c->len >= 8) result(c, (const char *)c->msg + 10, c->len - 8);
        return;
    }
    for (int i = 2; i + 1 < end; i += c->msg[i + 1] + 2)                /* list of: kind, length, data */
    {
        int n = c->msg[i + 1];
        if (i + 2 + n > end) return;
        if (c->msg[i] == 0x02) result(c, (const char *)c->msg + i + 2, n);
        else if (c->msg[i] == 0x04) result(c, "", 0);                   /* reason why there is no number */
    }
}

static void byte_in(cid_t *c, int v, bool long_mark)
{
    if (!c->n)
    {
        if (!long_mark || (v != 0x80 && v != 0x04)) return;             /* a message starts after a long mark tone */
        c->len = sizeof(c->msg);
    }
    c->msg[c->n++] = v;
    if (c->n == 2)
    {
        c->len = v;
        if (v < 3 || v + 3 > (int)sizeof(c->msg)) c->n = 0;
    }
    else if (c->n == c->len + 3)
    {
        message(c);
        c->n = 0;
    }
}

/* d > 0: upper tone (0), d < 0: lower tone (1). The bits are read in the middle, with interpolation. */
static void fsk_bits(cid_t *c, float d)
{
    float old = c->dprev;
    c->dprev = d;
    if (c->t < 0)
    {
        if (d <= 0)
        {
            if (c->mark < 100000) c->mark++;
            if (c->n && c->mark > 30 * BIT) c->n = 0;                   /* message broken off */
            return;
        }
        c->t = old < 0 ? d / (d - old) : 0.5f;                          /* start bit */
        c->bit = 0;
        c->val = 0;
        return;
    }
    c->t += 1;
    float at = (c->bit + 0.5f) * BIT;
    if (c->t < at) return;
    float f = c->t - at, v = d + (old - d) * f;                         /* value exactly at the middle of the bit */
    int b = v < 0;
    if (c->bit == 0 ? b : (c->bit == 9 && !b))                          /* wrong start or stop bit */
    {
        c->t = -1;
        c->mark = 0;
        if (c->bit == 9) c->n = 0;
        return;
    }
    if (c->bit >= 1 && c->bit <= 8) c->val |= b << (c->bit - 1);
    if (c->bit++ == 9)
    {
        byte_in(c, c->val, c->mark >= 25 * BIT);
        c->t = -1;
        c->mark = 0;
    }
}

/* ---------------------------------------------------------------- DTMF number */

static void dtmf_end(cid_t *c)
{
    if (c->dn >= 1)
    {
        if (c->dig[0] == 'B') result(c, "", 0);                         /* information code instead of a number */
        else
        {
            int k = c->dig[0] == 'A' || c->dig[0] == 'D';
            if (c->dn - k >= 3) result(c, c->dig + k, c->dn - k);
        }
    }
    c->dn = 0;
}

static void dtmf_block(cid_t *c)
{
    static const float fr[8] = {697, 770, 852, 941, 1209, 1336, 1477, 1633};
    float e = 1e-9f, g[8];
    int r = 0, k = 4;
    char key = 0;
    for (int i = 0; i < 160; i++) e += c->win[i] * c->win[i];
    if (e > 160 * 4e-9f)
    {
        for (int j = 0; j < 8; j++)
        {
            float w = 2 * cosf(PI2 * fr[j] / 8000), a = 0, b = 0;
            for (int i = 0; i < 160; i++)
            {
                float t = c->win[i] + w * a - b;
                b = a;
                a = t;
            }
            g[j] = (a * a + b * b - w * a * b) * (2.0f / 160);
            if (j < 4) { if (g[j] > g[r]) r = j; }
            else if (g[j] > g[k]) k = j;
        }
        float other = 0;
        for (int j = 0; j < 8; j++) if (j != r && j != k && g[j] > other) other = g[j];
        if (g[r] + g[k] > 0.55f * e && g[r] < 12 * g[k] && g[k] < 12 * g[r] && other < 0.35f * (g[r] < g[k] ? g[r] : g[k])) key = "123A456B789C*0#D"[r * 4 + k - 4];
    }
    if (key && key == c->last)
    {
        if (c->same < 100) c->same++;
    }
    else c->same = 1;
    c->last = key;
    if (key) c->quiet = 0;
    else if (c->quiet < 1000) c->quiet++;

    if (key && c->same == 2 && key != c->now)                           /* new key: seen in two blocks */
    {
        c->now = key;
        if (key == 'C' || key == '#') dtmf_end(c);
        else
        {
            if (key == 'A' || key == 'D' || key == 'B') c->dn = 0;      /* start mark */
            if (c->dn < CID_MAX) c->dig[c->dn++] = key;
        }
    }
    if (c->quiet >= 2) c->now = 0;                                      /* the same key can come again */
    if (c->quiet == 30) dtmf_end(c);                                    /* 300 ms silence */
}

/* ---------------------------------------------------------------- input */

/* second order high-pass, 500 Hz: mains hum and ringing */
static float highpass(float *s, float x)
{
    const float a1 = -1.45424f, a2 = 0.57406f, g = 0.75707f;
    float y = g * (x - 2 * s[0] + s[1]) - a1 * s[2] - a2 * s[3];
    s[1] = s[0];
    s[0] = x;
    s[3] = s[2];
    s[2] = y;
    return y;
}

void cid_feed(cid_t *c, const int16_t *s, int n)
{
    /* low-pass 650 Hz, 41 values, symmetrical: keeps 1050 to 2350 Hz, so mains harmonics up to 950 Hz stay out */
    static const float lp[21] = {
        -0.00090f, -0.00039f, 0.00042f, 0.00165f, 0.00317f, 0.00447f, 0.00466f,
        0.00281f, -0.00165f, -0.00838f, -0.01587f, -0.02149f, -0.02195f, -0.01425f,
        0.00337f, 0.03059f, 0.06465f, 0.10067f, 0.13260f, 0.15460f, 0.16244f};
    for (int k = 0; k < n; k++)
    {
        if (c->age < 0xFFFFFFF0u) c->age++;
        float x = highpass(c->h1[1], highpass(c->h1[0], s[k] * (1.0f / 32768)));

        /* FSK: shift 1700 Hz to 0, then look which way the phase turns */
        c->hp = c->hp ? c->hp - 1 : 40;
        c->ih[c->hp] = x * c->sine[(c->lo + 20) % 80];
        c->qh[c->hp] = -x * c->sine[c->lo];
        c->lo = (c->lo + 17) % 80;
        float i = 0, q = 0;
        for (int j = 0; j < 41; j++)
        {
            int p = c->hp + j < 41 ? c->hp + j : c->hp + j - 41;
            float w = lp[j < 21 ? j : 40 - j];
            i += w * c->ih[p];
            q += w * c->qh[p];
        }
        float d = (q * c->i1 - i * c->q1) / (i * i + q * q + c->i1 * c->i1 + c->q1 * c->q1 + 1e-12f);
        c->i1 = i;
        c->q1 = q;
        fsk_bits(c, 0.25f * d + 0.5f * c->d1 + 0.25f * c->d2);
        c->d2 = c->d1;
        c->d1 = d;

        /* DTMF: 20 ms windows, every 10 ms */
        c->win[c->wn++] = x;
        if (c->wn == 160)
        {
            dtmf_block(c);
            memmove(c->win, c->win + 80, 80 * sizeof(float));
            c->wn = 80;
        }
    }
}
