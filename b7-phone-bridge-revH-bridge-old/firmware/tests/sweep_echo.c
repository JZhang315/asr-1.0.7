/* Statistics of the echo canceller over many random lines and voices. Usage: sweep_echo [cases] [loudest echo, dB] [range, dB]
   Default: +2 dB, 14 dB = strong echo. With the bridge circuit R45, R46: sweep_echo 100 -12 35 */
#define main test_main
#include "test_all.c"
#undef main
static int cmp(const void *a, const void *b) { float x = *(float *)a, y = *(float *)b; return (x > y) - (x < y); }
int main(int c, char **v)
{
    int N = c > 1 ? atoi(v[1]) : 60, top = c > 2 ? atoi(v[2]) : 2, range = c > 3 ? atoi(v[3]) : 14; static float E1[999], E2[999], S[999];
    for (int k = 0; k < N; k++)
    {
        srand(k + 1); static line_dsp_t d; line_dsp_init(&d); int delay = rand() % 400; float g = powf(10, ((rand() % (range * 10)) / 10.0f + top - range) / 20), bend = (rand() % 12) / 100.0f;
        sp_t f = {0}, n = {0}; f.hz = 95 + rand() % 150; f.rate = (rand() % 100) / 100.0f; n.hz = 95 + rand() % 150; n.rate = (rand() % 100) / 100.0f; f.t = rand() % 9999; n.t = rand() % 9999; seed = k * 77 + 5; memset(hist, 0, sizeof hist); hp = 0;
        double a = 0, b = 0, a2 = 0, b2 = 0, dn = 0, de = 0; float hx = 0, hy = 0;
        for (int fr = 0; fr < 3000; fr++)
        {
            int16_t far[80], near[80]; float want[80]; bool dt = fr >= 1000 && fr < 1500;
            for (int i = 0; i < 80; i++) { float x = speech(&f, 5000), q = dt ? speech(&n, 5000 * (g > .7f ? .7f : .5f)) : 0; far[i] = (int16_t)x; hy = q - hx + .98f * hy; hx = q; want[i] = hy; near[i] = sat_(opto(echo(opto(x, bend), delay, g) + q + 3 * rnd(), bend / 2)); if (fr >= 300 && fr < 600) a += near[i] * (double)near[i]; if (fr >= 1700) a2 += near[i] * (double)near[i]; }
            line_dsp_from_line(&d, near, far, 80);
            for (int i = 0; i < 80; i++) { if (fr >= 300 && fr < 600) b += near[i] * (double)near[i]; if (fr >= 1700) b2 += near[i] * (double)near[i]; if (fr >= 1050 && fr < 1500) { dn += want[i] * want[i]; de += (near[i] - want[i]) * (double)(near[i] - want[i]); } }
        }
        E1[k] = db(a, b); E2[k] = db(a2, b2); S[k] = db(dn, de);
        if ((c < 3 && E2[k] < 20) || S[k] < 8) printf("case %d delay %d ms gain %.1f dB bend %.0f%% f %.0f/%.0f Hz: 3-6 s %.1f dB, 17-30 s %.1f dB, voice %.1f dB\n", k, delay / 8, 20 * log10f(g), bend * 100, f.hz, n.hz, E1[k], E2[k], S[k]);
    }
    qsort(E1, N, 4, cmp); qsort(E2, N, 4, cmp); qsort(S, N, 4, cmp);
    printf("echo removed 3-6 s after start: worst %.1f  10%% %.1f  median %.1f dB\necho removed later in the call: worst %.1f  10%% %.1f  median %.1f dB\nvoice quality while both talk : worst %.1f  10%% %.1f  median %.1f dB\n", E1[0], E1[N / 10], E1[N / 2], E2[0], E2[N / 10], E2[N / 2], S[0], S[N / 10], S[N / 2]);
    return 0;
}
