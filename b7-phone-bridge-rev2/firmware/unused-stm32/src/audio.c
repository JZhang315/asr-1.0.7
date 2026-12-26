#include "audio.h"
#include "b7_config.h"
#include "line_dsp.h"
#include "rate.h"
#include <string.h>
#include <math.h>

#define N8          (AUDIO_BLOCK / 8)       /* 40 samples at 8 kHz */
#define RING        1024                    /* 128 ms, power of two */
#define TARGET      200                     /* 25 ms: one eSCO interval, one mSBC frame and one block, with reserve */

/* one writer, one reader: safe between the main loop and the interrupt */
typedef struct { int16_t b[RING]; volatile uint32_t w, r; } ring_t;

static struct
{
    volatile bool line, bt;
    volatile int rate;
    line_dsp_t dsp;
    caller_id_t cid;
    dec64_t dl, dc;
    int64_up_t up;
    dec16_t d2;
    int16_up_t u2;
    float odd;
    bool have_odd, have_even;
    float even;
    int16_t ref[2][N8];                     /* what the DAC plays now / next */
    float shape[2];
    ring_t to_line, to_bt;
    volatile bool to_line_run;
    char keys[64];                          /* digits that wait for dialling */
    volatile uint32_t keys_w, keys_r;
    uint32_t blocks_r;
    volatile cid_kind_t caller;
    char number[24];
    volatile uint32_t under, over;
    float err, integ;
    float gain_rx, gain_tx;
} A;

static int fill(const ring_t *r) { return (int)(r->w - r->r); }

static void put(ring_t *r, const int16_t *s, int n)
{
    if (fill(r) + n > RING) { A.over++; return; }
    for (int i = 0; i < n; i++) r->b[(r->w + i) & (RING - 1)] = s[i];
    __atomic_thread_fence(__ATOMIC_RELEASE);
    r->w += n;
}

static bool get(ring_t *r, int16_t *s, int n)
{
    if (fill(r) < n) return false;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    for (int i = 0; i < n; i++) s[i] = r->b[(r->r + i) & (RING - 1)];
    r->r += n;
    return true;
}

static int16_t sat(float v)
{
    v *= 32768.0f;
    return v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : (int16_t)lrintf(v);
}

void audio_init(void)
{
    memset(&A, 0, sizeof(A));
    rate_init();
    line_dsp_init(&A.dsp);
    cid_init(&A.cid);
    A.gain_rx = powf(10.0f, LINE_RX_DB / 20.0f);
    A.gain_tx = powf(10.0f, LINE_TX_DB / 20.0f);
}

void audio_line(bool off_hook)
{
    if (off_hook == A.line) return;
    A.line = false;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (off_hook)
    {
        line_dsp_init(&A.dsp);
        line_dsp_set_gain(&A.dsp, LINE_RX_DIG_DB);
        memset(A.ref, 0, sizeof(A.ref));
        A.keys_r = A.keys_w;
        A.blocks_r = 0;
    }
    else cid_init(&A.cid);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    A.line = off_hook;
}

void audio_bt_start(int rate)
{
    A.bt = false;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    A.to_line.r = A.to_line.w = A.to_bt.r = A.to_bt.w = 0;
    memset(&A.d2, 0, sizeof(A.d2));
    memset(&A.u2, 0, sizeof(A.u2));
    A.have_odd = A.have_even = false;
    A.to_line_run = false;
    A.err = A.integ = 0;
    A.rate = rate;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    A.bt = true;
}

void audio_bt_stop(void)
{
    A.bt = false;
    A.to_line_run = false;
    A.integ = A.err = 0;
}

void audio_block(const uint16_t *line_adc, const uint16_t *cid_adc, int step, uint16_t *dac_p, uint16_t *dac_n, int dac_step)
{
    int16_t near[N8], out[N8] = {0};
    float in8[8], o8[8];

    if (!A.line)
    {
        for (int i = 0; i < N8; i++)
        {
            for (int k = 0; k < 8; k++) in8[k] = (cid_adc[(8 * i + k) * step] - 32768) * (1.0f / 32768);
            near[i] = sat(rate_down8(&A.dc, in8));
        }
        cid_feed(&A.cid, near, N8);
        if (A.caller == CID_NONE)
        {
            char number[24];
            cid_kind_t k = cid_get(&A.cid, number);
            if (k != CID_NONE)
            {
                memcpy(A.number, number, sizeof(number));
                __atomic_thread_fence(__ATOMIC_RELEASE);
                A.caller = k;
            }
        }
    }
    else
    {
        for (int i = 0; i < N8; i++)
        {
            for (int k = 0; k < 8; k++) in8[k] = (line_adc[(8 * i + k) * step] - 32768) * (1.0f / 32768);
            near[i] = sat(A.gain_rx * rate_down8(&A.dl, in8));
        }
        /* this input block was recorded while the DAC played ref[0] */
        line_dsp_from_line(&A.dsp, near, A.ref[0], N8);
        if (A.bt) put(&A.to_bt, near, N8);

        if (A.bt)
        {
            if (!A.to_line_run && fill(&A.to_line) >= TARGET) A.to_line_run = true;
            if (A.to_line_run && !get(&A.to_line, out, N8))
            {
                memset(out, 0, sizeof(out));
                A.to_line_run = false;
                A.under++;
            }
        }
        if (A.keys_r != A.keys_w && !line_dsp_dialling(&A.dsp))
        {
            char d[2] = {A.keys[A.keys_r & 63], 0};
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            line_dsp_dial(&A.dsp, d);
            A.keys_r++;
        }
        line_dsp_to_line(&A.dsp, out, N8);
    }
    memcpy(A.ref[0], A.ref[1], sizeof(A.ref[0]));
    memcpy(A.ref[1], out, sizeof(out));

    for (int i = 0; i < N8; i++)
    {
        rate_up8(&A.up, out[i] * (1.0f / 32768), o8);
        for (int k = 0; k < 8; k++)
        {
            /* 12 bit converter, two halves: the rounding error is moved to high frequencies */
            float v = o8[k] * A.gain_tx * 2047.0f, x;
            int c, j = (8 * i + k) * dac_step;
            if (v > 2040.0f) v = 2040.0f;
            if (v < -2040.0f) v = -2040.0f;
            x = v - A.shape[0];
            c = (int)lrintf(x);
            A.shape[0] = c - x;
            dac_p[j] = (uint16_t)(2048 + c);
            dac_n[j] = (uint16_t)(2048 - c);
        }
    }

    /* Both rings together show the difference of the clocks: if our clock is too fast, to_bt fills and to_line runs empty. */
    if (A.bt && A.to_line_run)
    {
        float e = 0.5f * (fill(&A.to_line) - fill(&A.to_bt));
        A.err += (e - A.err) * 0.01f;                       /* 0.5 s */
        A.integ += A.err * 0.0005f;
        if (A.integ > 150) A.integ = 150;
        if (A.integ < -150) A.integ = -150;
    }
}

float audio_trim_ppm(void)
{
    float p;
    if (!A.bt || !A.to_line_run) return 0;
    p = 3.0f * A.err + A.integ;                             /* 10 samples off -> 30 ppm */
    return p > 400 ? 400 : p < -400 ? -400 : p;
}

void audio_bt_in(const int16_t *pcm, int n)
{
    int16_t o[128];
    int m = 0;
    if (!A.bt) return;
    if (A.rate == 8000)
    {
        put(&A.to_line, pcm, n);
        return;
    }
    for (int i = 0; i < n; i++)
    {
        float v = pcm[i] * (1.0f / 32768);
        if (!A.have_odd) A.odd = v;
        else o[m++] = sat(rate_down2(&A.d2, A.odd, v));
        A.have_odd = !A.have_odd;
        if (m == 128)
        {
            put(&A.to_line, o, m);
            m = 0;
        }
    }
    put(&A.to_line, o, m);
}

void audio_bt_out(int16_t *pcm, int n)
{
    memset(pcm, 0, n * sizeof(*pcm));
    if (!A.bt) return;
    if (A.rate == 8000)
    {
        if (fill(&A.to_bt) > TARGET + 2 * n + 80) A.to_bt.r += fill(&A.to_bt) - TARGET;    /* start, or after a break: drop old voice */
        if (!get(&A.to_bt, pcm, n)) A.under++;
        return;
    }
    if (fill(&A.to_bt) > TARGET + n + 80) A.to_bt.r += fill(&A.to_bt) - TARGET;
    for (int i = 0; i < n; )
    {
        int16_t s = 0;
        float o[2];
        if (A.have_even)
        {
            pcm[i++] = sat(A.even);
            A.have_even = false;
            continue;
        }
        if (!get(&A.to_bt, &s, 1)) { A.under++; return; }
        rate_up2(&A.u2, s * (1.0f / 32768), o);
        pcm[i++] = sat(o[0]);
        A.even = o[1];
        A.have_even = true;
    }
}

void audio_dial(const char *digits)
{
    for (; *digits && A.keys_w - A.keys_r < 64; digits++)
    {
        A.keys[A.keys_w & 63] = *digits;
        __atomic_thread_fence(__ATOMIC_RELEASE);
        A.keys_w++;
    }
}

bool audio_dialling(void) { return A.line && (A.keys_r != A.keys_w || line_dsp_dialling(&A.dsp)); }
int  audio_tone(void) { return A.line ? (int)line_dsp_tone(&A.dsp) : LD_TONE_NONE; }

bool audio_level(bool *tone, float *db, float *far_db)
{
    uint32_t n = A.dsp.blocks;
    if (!A.line || n == A.blocks_r) return false;
    A.blocks_r = n;
    *tone = A.dsp.tone_on;
    *db = A.dsp.blk_db;
    *far_db = A.dsp.blk_far_db;
    return true;
}

cid_kind_t audio_caller(char *number)
{
    cid_kind_t k = A.caller;
    if (k == CID_NONE) return k;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    memcpy(number, A.number, sizeof(A.number));
    A.caller = CID_NONE;
    return k;
}

void audio_stats(uint32_t *underruns, uint32_t *overruns, int *fill_ms)
{
    *underruns = A.under;
    *overruns = A.over;
    *fill_ms = fill(&A.to_line) / 8;
}
