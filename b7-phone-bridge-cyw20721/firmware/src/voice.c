#include "voice.h"
#include "b7_config.h"
#include "line_dsp.h"
#include "rate.h"
#include "delay.h"
#include <string.h>
#include <math.h>

#define KEYS    64

static struct
{
    volatile bool line;
    line_dsp_t dsp;
    caller_id_t cid;            /* own memory: a voice task can still be busy with dsp when the call ends */
    rate_down_t in, ref, tx;
    rate_up_t out, line_up;
    char keys[KEYS];                                    /* digits that wait for dialling */
    volatile uint32_t keys_w, keys_r;
    uint32_t blocks;
    delay_t_ dly;               /* kept between calls: the delay belongs to the chip, not to the line */
    int bulk;                   /* samples that the canceller skips */
    int16_t hist[1024];
    uint32_t hw;
    volatile cid_kind_t caller;
    char number[24];
} V;

#define FENCE() __asm__ volatile("" ::: "memory")       /* one processor: the compiler must keep the order */

static int16_t sat(float v)
{
    v *= 32768.0f;
    return v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : (int16_t)lrintf(v);
}

void voice_init(void)
{
    memset(&V, 0, sizeof(V));
    rate_init();
    cid_init(&V.cid);
}

void voice_line(bool off_hook)
{
    if (off_hook == V.line) return;
    if (off_hook)
    {
        line_dsp_init(&V.dsp);
        line_dsp_set_gain(&V.dsp, LINE_RX_DIG_DB);
        memset(&V.in, 0, sizeof(V.in));
        memset(&V.ref, 0, sizeof(V.ref));
        memset(&V.tx, 0, sizeof(V.tx));
        memset(&V.out, 0, sizeof(V.out));
        memset(&V.line_up, 0, sizeof(V.line_up));
        V.keys_r = V.keys_w;
        V.blocks = 0;
        FENCE();
        V.line = true;
    }
    else
    {
        V.line = false;
        FENCE();
        cid_init(&V.cid);
    }
}

/* echo canceller behind a delay line */
static void from_line(int16_t *near, const int16_t *far, int n)
{
    int16_t old[32];
    for (int i = 0; i < n; i += 32)
    {
        int k = n - i < 32 ? n - i : 32;
        bool found = false;
        for (int j = 0; j < k; j++)
        {
            V.hist[V.hw++ & 1023] = far[i + j];
            old[j] = V.hist[(V.hw - 1 - V.bulk) & 1023];
            if (dly_feed(&V.dly, far[i + j] / 32768.0f, near[i + j] / 32768.0f)) found = true;
        }
        line_dsp_from_line(&V.dsp, near + i, old, k);
        if (!found) continue;
        int b = V.dly.lag > 40 ? V.dly.lag - 40 : 0;            /* start 5 ms before the echo */
        if (b < 32 && V.dly.lag < LD_LEC_TAPS - 80) b = 0;
        if (b != V.bulk)
        {
            V.bulk = b;
            line_dsp_echo_reset(&V.dsp);
        }
    }
}

int voice_delay(void) { return V.dly.found ? V.dly.lag : -1; }

void voice_to_line(int16_t *pcm, int n, int rate)
{
    if (!V.line)
    {
        memset(pcm, 0, n * sizeof(*pcm));
        return;
    }
    for (int i = 0; i < n; )
    {
        int16_t b[32];
        int k = 0, step = rate == 16000 ? 2 : 1;
        for (int j = i; j < n && k < 32; j += step, k++) b[k] = step == 1 ? pcm[j] : sat(rate_down2(&V.tx, pcm[j] / 32768.0f, pcm[j + 1] / 32768.0f));
        if (V.keys_r != V.keys_w && !line_dsp_dialling(&V.dsp))
        {
            char d[2] = {V.keys[V.keys_r % KEYS], 0};
            line_dsp_dial(&V.dsp, d);
            FENCE();
            V.keys_r++;
        }
        line_dsp_to_line(&V.dsp, b, k);
        for (int j = 0; j < k; j++, i += step)
        {
            float o[2];
            if (step == 1) { pcm[i] = b[j]; continue; }
            rate_up2(&V.line_up, b[j] / 32768.0f, o);
            pcm[i] = sat(o[0]);
            pcm[i + 1] = sat(o[1]);
        }
    }
}

void voice_from_line(const int16_t *in, const int16_t *ref, int16_t *out, int n, int rate)
{
    if (!V.line)
    {
        memset(out, 0, n * sizeof(*out));
        return;
    }
    if (rate != 16000)
    {
        if (out != in) memcpy(out, in, n * sizeof(*out));
        from_line(out, ref, n);
        return;
    }
    for (int i = 0; i < n; )
    {
        int16_t near[32], far[32];
        int k = 0;
        for (int j = i; j < n && k < 32; j += 2, k++)
        {
            near[k] = sat(rate_down2(&V.in, in[j] / 32768.0f, in[j + 1] / 32768.0f));
            far[k] = sat(rate_down2(&V.ref, ref[j] / 32768.0f, ref[j + 1] / 32768.0f));
        }
        from_line(near, far, k);
        for (int j = 0; j < k; j++, i += 2)
        {
            float o[2];
            rate_up2(&V.out, near[j] / 32768.0f, o);
            out[i] = sat(o[0]);
            out[i + 1] = sat(o[1]);
        }
    }
}

void voice_on_hook(const int16_t *pcm, int n)
{
    char number[24];
    cid_kind_t k;
    if (V.line) return;
    cid_feed(&V.cid, pcm, n);
    if (V.caller != CID_NONE || (k = cid_get(&V.cid, number)) == CID_NONE) return;
    memcpy(V.number, number, sizeof(number));
    FENCE();
    V.caller = k;
}

void voice_dial(const char *digits)
{
    for (; *digits && V.keys_w - V.keys_r < KEYS; digits++)
    {
        V.keys[V.keys_w % KEYS] = *digits;
        FENCE();
        V.keys_w++;
    }
}

bool voice_dialling(void) { return V.line && (V.keys_r != V.keys_w || line_dsp_dialling(&V.dsp)); }
int  voice_tone(void) { return V.line ? (int)line_dsp_tone(&V.dsp) : LD_TONE_NONE; }

bool voice_level(bool *tone, float *db, float *far_db)
{
    if (!V.line || V.dsp.blocks == V.blocks) return false;
    V.blocks = V.dsp.blocks;
    *tone = V.dsp.tone_on;
    *db = V.dsp.blk_db;
    *far_db = V.dsp.blk_far_db;
    return true;
}

cid_kind_t voice_caller(char *number)
{
    cid_kind_t k = V.caller;
    if (k == CID_NONE) return k;
    memcpy(number, V.number, sizeof(V.number));
    FENCE();
    V.caller = CID_NONE;
    return k;
}
