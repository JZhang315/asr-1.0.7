/* The whole voice path with a short canceller (LD_LEC_TAPS=256) and any delay of the chip: is our own voice removed? */
#include "t.h"
#include "voice.h"
#include "line_dsp.h"
static float hist[4096]; static int hp;
static float path(float x, int delay, float g) { static const float h[8] = {.1f, .6f, 1, .5f, -.25f, -.2f, .1f, .05f}; hist[++hp & 4095] = x; float y = 0; for (int k = 0; k < 8; k++) y += h[k] * hist[(hp - delay - k) & 4095]; return y * g; }
static void one(int delay, float db, int rate, float noise)
{
    voice_init(); voice_line(true); memset(hist, 0, sizeof(hist)); hp = 0; seed = 5 + delay;
    sp_t f = {0}; int st = rate / 8000; double in = 0, res = 0; float g = powf(10, -db / 20);
    for (int b = 0; b < 8 * 100; b++)
    {
        int16_t a[160], ref[160], nr[160], out[160];
        for (int i = 0; i < 80; i++) { float v = speech(&f, 5000); for (int k = 0; k < st; k++) a[i * st + k] = sat16(v); }
        voice_to_line(a, 80 * st, rate); memcpy(ref, a, sizeof(ref));
        for (int i = 0; i < 80; i++) { float n = path(ref[i * st], delay, g) + noise * gauss(); for (int k = 0; k < st; k++) nr[i * st + k] = sat16(n); }
        voice_from_line(nr, ref, out, 80 * st, rate);
        if (b >= 500) for (int i = 0; i < 80; i++) { in += nr[i * st] * (double)nr[i * st]; res += out[i * st] * (double)out[i * st] / 4; }        /* /4: the path has 6 dB more gain */
    }
    float erle = 10 * log10(in / (res + 1));
    CHECK(erle > 15, "delay %2d ms, echo %3.0f dB, %d Hz: measured %5.1f ms, %.1f dB removed", delay / 8, -db, rate, voice_delay() / 8.0, erle);
}
int main(int argc, char **argv)
{
    int part = argc > 1 ? atoi(argv[1]) : 0; static const int d[3][4] = {{0, 40, 120, 200}, {240, 300, 360, 400}, {440, 470, 24, 160}};
    for (int i = 0; i < 4; i++) { one(d[part][i], 0, 8000, 10); one(d[part][i], 12, part == 1 ? 16000 : 8000, 10); }
    END("delay finder");
}
