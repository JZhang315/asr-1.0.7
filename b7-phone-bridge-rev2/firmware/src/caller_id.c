#include "caller_id.h"
#include <string.h>
#include <math.h>

#define PI2     6.28318531f
#define FS      8000.0f
#define BIT     (FS / 1200.0f)
#define WIN     7                       /* about one bit */
#define MIN_PWR 1e-6f                   /* -60 dBFS */

void cid_init(caller_id_t *c)
{
    memset(c, 0, sizeof(*c));
    static const float hz[2][2] = {{1200, 2200}, {1300, 2100}};     /* mark, space: Bell 202 and V.23 */
    for (int k = 0; k < 2; k++)
        for (int j = 0; j < 2; j++)
        {
            c->f[k].osc[2 * j] = 1;
            c->f[k].rot[2 * j] = cosf(PI2 * hz[k][j] / FS);
            c->f[k].rot[2 * j + 1] = sinf(PI2 * hz[k][j] / FS);
        }
    c->f[0].bit = c->f[1].bit = -1;
    c->last = -1;
}

static void result(caller_id_t *c, cid_kind_t kind, const char *s, int n)
{
    int k = 0;
    if (c->kind == CID_NUMBER) return;
    for (int i = 0; i < n && k < (int)sizeof(c->number) - 1; i++)
        if ((s[i] >= '0' && s[i] <= '9') || s[i] == '*' || s[i] == '#' || (s[i] == '+' && !k)) c->number[k++] = s[i];
    c->number[k] = 0;
    c->kind = kind == CID_NUMBER && k ? CID_NUMBER : CID_HIDDEN;
}

cid_kind_t cid_get(caller_id_t *c, char *number)
{
    cid_kind_t k = c->kind;
    if (k == CID_NONE) return k;
    strcpy(number, k == CID_NUMBER ? c->number : "");
    c->kind = CID_NONE;
    return k;
}

/* ---------------------------------------------------------------- FSK */

/* The checksum has only 8 bits: 1 of 256 destroyed messages would pass. So the text must make sense too. */
static bool digits_ok(const uint8_t *s, int n)
{
    if (n < 1 || n > 20) return false;
    for (int i = 0; i < n; i++) if (!((s[i] >= '0' && s[i] <= '9') || s[i] == '*' || s[i] == '#' || s[i] == '+' || s[i] == ' ' || s[i] == '-')) return false;
    return true;
}

static void message(caller_id_t *c, const uint8_t *m)
{
    int len = m[1];
    const uint8_t *p = m + 2, *end = p + len;
    if (m[0] == 0x04)                   /* single data message: MMDDhhmm + number */
    {
        if (len <= 8 || !digits_ok(p, 8)) return;
        p += 8;
        if (*p != 'P' && *p != 'O' && !digits_ok(p, (int)(end - p))) return;
        result(c, (*p == 'P' || *p == 'O') ? CID_HIDDEN : CID_NUMBER, (const char *)p, (int)(end - p));
        return;
    }
    for (const uint8_t *q = p; q < end; q += 2 + q[1])
        if (q + 2 > end || q + 2 + q[1] > end || (q[0] == 0x01 && !(q[1] == 8 && digits_ok(q + 2, 8))) || (q[0] == 0x02 && q[1] && !digits_ok(q + 2, q[1]))) return;
    while (p + 2 <= end && p + 2 + p[1] <= end)
    {
        if (p[0] == 0x02) result(c, CID_NUMBER, (const char *)p + 2, p[1]);
        else if (p[0] == 0x04) result(c, CID_HIDDEN, "", 0);
        p += 2 + p[1];
    }
}

static void byte(caller_id_t *c, cid_fsk_t *f, uint8_t b)
{
    f->idle = 0;
    if (!f->n && b != 0x04 && b != 0x80) return;
    if (!f->n) f->weak = 0;
    f->msg[f->n++] = b;
    if (f->n >= 3 && f->n == f->msg[1] + 3)
    {
        uint8_t s = 0;
        for (int i = 0; i < f->n; i++) s += f->msg[i];
        if (!s && f->weak * 12 <= f->n)
        {
            message(c, f->msg);
            c->f[0].n = c->f[1].n = 0;
        }
        f->n = 0;
    }
}

static void fsk(caller_id_t *c, cid_fsk_t *f, float x)
{
    float a, b, d, pwr;
    int i = f->i;
    f->i = i + 1 == WIN ? 0 : i + 1;
    f->smi -= f->mi[i]; f->smq -= f->mq[i]; f->ssi -= f->si[i]; f->ssq -= f->sq[i];
    f->mi[i] = x * f->osc[0]; f->mq[i] = x * f->osc[1];
    f->si[i] = x * f->osc[2]; f->sq[i] = x * f->osc[3];
    f->smi += f->mi[i]; f->smq += f->mq[i]; f->ssi += f->si[i]; f->ssq += f->sq[i];
    for (int k = 0; k < 4; k += 2)      /* turn both oscillators one step */
    {
        float u = f->osc[k] * f->rot[k] - f->osc[k + 1] * f->rot[k + 1];
        f->osc[k + 1] = f->osc[k] * f->rot[k + 1] + f->osc[k + 1] * f->rot[k];
        f->osc[k] = u;
    }
    if (!i)                             /* remove rounding drift */
    {
        for (int k = 0; k < 4; k += 2)
        {
            float g = 1.5f - 0.5f * (f->osc[k] * f->osc[k] + f->osc[k + 1] * f->osc[k + 1]);
            f->osc[k] *= g;
            f->osc[k + 1] *= g;
        }
        f->smi = f->smq = f->ssi = f->ssq = 0;
        for (int k = 0; k < WIN; k++) { f->smi += f->mi[k]; f->smq += f->mq[k]; f->ssi += f->si[k]; f->ssq += f->sq[k]; }
    }
    a = sqrtf(f->smi * f->smi + f->smq * f->smq);
    b = sqrtf(f->ssi * f->ssi + f->ssq * f->ssq);
    pwr = (a * a + b * b) / (WIN * WIN);
    d = pwr > MIN_PWR ? (a - b) / (a + b) : 0;      /* +1 = mark, -1 = space */
    f->idle++;
    if (f->n && f->idle > (int)(30 * BIT)) f->n = 0;                    /* the message broke off */

    if (f->bit < 0)
    {
        if (f->d1 > 0 && d <= 0 && pwr > MIN_PWR)                       /* start bit begins between the last two samples */
        {
            f->bit = 0;
            f->t = BIT / 2 - d / (d - f->d1 - 1e-9f);
            f->byte = 0;
        }
    }
    else if ((f->t -= 1.0f) <= 0)
    {
        float v = d + (f->d1 - d) * -f->t;          /* value at the exact time */
        bool one = v > 0;
        if (fabsf(v) < 0.15f) f->weak++;            /* bit that could be wrong */
        f->t += BIT;
        if (f->bit == 0 && one) f->bit = -1;        /* was only noise */
        else if (f->bit == 9)
        {
            if (one) byte(c, f, f->byte);
            else f->n = 0;
            f->bit = -1;
        }
        else
        {
            if (f->bit) f->byte = (uint8_t)(f->byte >> 1 | (one ? 0x80 : 0));
            f->bit++;
        }
    }
    f->d1 = d;
}

/* ---------------------------------------------------------------- DTMF */

static float goertzel(const int16_t *s, int n, float hz)
{
    float k = 2.0f * cosf(PI2 * hz / FS), a = 0, b = 0;
    for (int i = 0; i < n; i++)
    {
        float t = s[i] * (1.0f / 32768) + k * a - b;
        b = a;
        a = t;
    }
    return (a * a + b * b - k * a * b) * 2.0f / n;
}

static int dtmf_key(const int16_t *s, int n)
{
    static const float hz[8] = {697, 770, 852, 941, 1209, 1336, 1477, 1633};
    float g[8], e = 1e-9f, r, k;            /* energies */
    int a = 0, b = 4;
    for (int i = 0; i < n; i++) e += (s[i] * (1.0f / 32768)) * (s[i] * (1.0f / 32768));
    if (e < n * 2e-6f) return -1;                                       /* -57 dBFS */
    for (int i = 0; i < 8; i++) g[i] = goertzel(s, n, hz[i]);
    for (int i = 1; i < 4; i++) if (g[i] > g[a]) a = i;
    for (int i = 5; i < 8; i++) if (g[i] > g[b]) b = i;
    for (int j = -1; j <= 1; j += 2)                                    /* the sender may be 1.5 % off */
    {
        float x = goertzel(s, n, hz[a] * (1 + 0.012f * j)), y = goertzel(s, n, hz[b] * (1 + 0.012f * j));
        if (x > g[a]) g[a] = x;
        if (y > g[b]) g[b] = y;
    }
    r = g[a]; k = g[b];
    if (r + k < 0.7f * e || r > 10 * k || k > 10 * r) return -1;        /* two clean tones of similar level */
    for (int i = 0; i < 4; i++) if (i != a && g[i] > 0.2f * r) return -1;
    for (int i = 4; i < 8; i++) if (i != b && g[i] > 0.2f * k) return -1;
    return a * 4 + b - 4;
}

static void digits_done(caller_id_t *c, bool good)
{
    if (good)
    {
        if (c->start == 'B' || c->dn < 3) result(c, CID_HIDDEN, "", 0);     /* only a code: number not available */
        else result(c, CID_NUMBER, c->digits, c->dn);
    }
    c->dn = 0;
    c->start = 0;
}

static void digit(caller_id_t *c, char k)
{
    c->quiet = 0;
    if (k == 'A' || k == 'D' || k == 'B')
    {
        if (c->start && c->dn >= 3) digits_done(c, c->start != 'B');
        c->start = k;
        c->dn = 0;
    }
    else if (k == 'C' || k == '#')
    {
        /* without a start sign, "#" can come from somebody who dials on the wired telephone: not a caller number */
        digits_done(c, c->start || (k == 'C' && c->dn >= 3));
    }
    else if (c->dn < (int)sizeof(c->digits) - 1) c->digits[c->dn++] = k;
}

static void dtmf(caller_id_t *c)        /* every 102 samples (12.75 ms), window 25.5 ms */
{
    int k = dtmf_key(c->buf, 204);
    if (k >= 0 && k == c->last)
    {
        if (++c->same == 2 && !c->counted)
        {
            digit(c, "123A456B789C*0#D"[k]);
            c->counted = true;
        }
        c->gone = 0;
    }
    else if (k >= 0)
    {
        c->last = k;
        c->same = 1;
        c->counted = false;
        c->gone = 0;
    }
    else if (c->last >= 0 && ++c->gone >= 2)
    {
        c->last = -1;
        c->same = 0;
        c->counted = false;
    }
    if (k >= 0) c->quiet = 0;
    else if ((c->dn || c->start) && ++c->quiet > 55)                    /* 0.7 s: no more digits */
        digits_done(c, (c->start == 'A' || c->start == 'D') && c->dn >= 3);
}

void cid_feed(caller_id_t *c, const int16_t *x, int n)
{
    for (int i = 0; i < n; i++)
    {
        float v = x[i] * (1.0f / 32768);
        fsk(c, &c->f[0], v);
        fsk(c, &c->f[1], v);
        c->buf[c->bn++] = x[i];
        if (c->bn == 204)
        {
            dtmf(c);
            memmove(c->buf, c->buf + 102, 102 * sizeof(c->buf[0]));
            c->bn = 102;
        }
    }
}
