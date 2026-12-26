/* echo canceller, same tests as Rev H */
#include "t.h"
#include "line_dsp.h"
static float db(double a, double b) { return 10 * log10((a + 1e-9) / (b + 1e-9)); }

/* hybrid echo: codec/buffer delay + short dispersive response, given echo return loss */
static float hist[4096]; static int hp;
static float echo(float x, int delay, float g)
{
    hist[hp & 4095] = x; float y = 0; static const float h[] = {0.2f, 0.7f, 1.0f, 0.4f, -0.5f, -0.35f, 0.1f, 0.2f, 0.05f, -0.1f};
    for (int k = 0; k < 10; k++) y += h[k] * hist[(hp - delay - k) & 4095];
    hp++; return g * y / 1.55f;
}
/* optocouplers: response bends by a few percent at full level (second and third harmonic) */
static int16_t sat_(float v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v; }
static float opto(float x, float k) { float u = x / 32768; return 32768 * (u + k * u * u - 0.5f * k * u * u * u); }
static void echo_case(int delay, float erl_db, float bend)
{
    static line_dsp_t d; line_dsp_init(&d); sp_t f = {0}, nr = {0}; nr.hz = 205; nr.rate = 0.77f; memset(hist, 0, sizeof hist); hp = 0; seed = 7;
    double ein = 0, eout = 0, dn = 0, de = 0; float hx = 0, hy = 0; float g = powf(10, -erl_db / 20);
    for (int fr = 0; fr < 1400; fr++)
    {
        int16_t far[LD_FRAME], near[LD_FRAME], ref[LD_FRAME]; float want[LD_FRAME];
        for (int i = 0; i < LD_FRAME; i++)
        {
            float x = speech(&f, 5000), n = 0;
            if (fr >= 800 && fr < 1100) n = speech(&nr, 5000);        /* double talk for 3 s */
            far[i] = ref[i] = (int16_t)x; hy = n - hx + 0.98f * hy; hx = n; want[i] = hy; /* same DC filter as the product code */ near[i] = sat_(opto(echo(opto(x, bend), delay, g) + n + 3 * rnd(), bend / 2));
            if (fr >= 500 && fr < 800) ein += (double)near[i] * near[i];
        }
        line_dsp_from_line(&d, near, far, LD_FRAME);
        for (int i = 0; i < LD_FRAME; i++)
        {
            if (fr >= 500 && fr < 800) eout += (double)near[i] * near[i];
            if (fr >= 850 && fr < 1100) { dn += (double)want[i] * want[i]; de += (near[i] - want[i]) * (double)(near[i] - want[i]); }
        }
    }
    float erle = db(ein, eout), snr = db(dn, de);
    CHECK(erle > 20, "echo: delay %2d ms, echo at %+.0f dB, optocoupler bend %.0f%% -> %.1f dB removed", delay / 8, -erl_db, bend * 100, erle);
    CHECK(snr > 12, "      other person's voice while both talk: distortion %.1f dB below voice", snr);
}
/* the bridge circuit on the board can make the echo very weak: the other person's voice must stay clean then too */
static void weak_echo_case(float erl_db, float voice)
{
    static line_dsp_t d; line_dsp_init(&d); sp_t f = {0}, nr = {0}; nr.hz = 205; nr.rate = 0.77f; memset(hist, 0, sizeof hist); hp = 0; seed = 7;
    double eo = 0, dn = 0, de = 0; float hx = 0, hy = 0, g = powf(10, -erl_db / 20);
    for (int fr = 0; fr < 1400; fr++)
    {
        int16_t far[LD_FRAME], near[LD_FRAME]; float want[LD_FRAME];
        for (int i = 0; i < LD_FRAME; i++) { float x = speech(&f, 5000), n = fr >= 800 && fr < 1100 ? speech(&nr, voice) : 0; far[i] = (int16_t)x; hy = n - hx + 0.98f * hy; hx = n; want[i] = hy; near[i] = sat_(opto(echo(opto(x, .08f), 80, g) + n + 3 * rnd(), .04f)); }
        line_dsp_from_line(&d, near, far, LD_FRAME);
        for (int i = 0; i < LD_FRAME; i++) { if (fr >= 500 && fr < 800) eo += (double)near[i] * near[i]; if (fr >= 850 && fr < 1100) { dn += (double)want[i] * want[i]; de += (near[i] - want[i]) * (double)(near[i] - want[i]); } }
    }
    float left = db(eo / 24000, 32768.0 * 32768.0), snr = db(dn, de);
    CHECK(left < -60 && snr > 15, "weak echo (%.0f dB), %s voice of the other person: echo left %.0f dB of full scale, distortion %.1f dB below voice", -erl_db, voice > 3000 ? "normal" : "quiet", left, snr);
}
int main(int argc, char **argv)
{
    int part = argc > 1 ? atoi(argv[1]) : 0;
    int dl[] = {0, 80, 160, 240, 320, 400}; float el[] = {0, 0, 6, 0, 12, -1}, bd[] = {0, .08f, .08f, .15f, .08f, .08f};
    if (part < 2) for (int i = part * 3; i < part * 3 + 3; i++) echo_case(dl[i], el[i], bd[i]);
    else { weak_echo_case(20, 1500); weak_echo_case(35, 5000); weak_echo_case(45, 5000); weak_echo_case(45, 1500); }
    END("echo canceller");
}
