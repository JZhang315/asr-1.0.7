/* PC tests: gcc -O2 -I../src test_all.c ../src/line_dsp.c ../src/phone_fsm.c -lm */
#include "line_dsp.h"
#include "phone_fsm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
static int fails, checks;
#define CHECK(c, ...) do { checks++; int ok_ = (c); printf("%s  ", ok_ ? "ok  " : "FAIL"); printf(__VA_ARGS__); printf("\n"); fails += !ok_; } while (0)
static unsigned seed = 1;
static float rnd(void) { seed = seed * 1103515245u + 12345u; return ((seed >> 16) & 0x7fff) / 16384.0f - 1.0f; }

/* speech-like signal: coloured noise with syllables */
typedef struct { float a, b; int t; float ph, hz, rate; } sp_t;   /* pitch and syllable rate differ per speaker */
static float speech(sp_t *s, float lvl)
{
    float n = rnd(); s->a = 0.85f * s->a + n; s->b = 0.5f * s->b + s->a - 0.9f * s->a * 0.5f; float hz = (s->hz ? s->hz : 140) * (1 + 0.12f * sinf(6.2832f * 0.9f * (s->rate + 1) * s->t / 8000.0f)); s->ph = fmodf(s->ph + 6.2832f * hz / 8000, 6.2831853f);
    float env = 0.5f + 0.5f * sinf(6.2832f * (3.3f + s->rate) * s->t / 8000.0f + 1.3f * sinf(6.2832f * 0.7f * s->t / 8000.0f)); s->t++;
    return lvl * env * env * (0.25f * s->b + 0.8f * sinf(s->ph) + 0.5f * sinf(3 * s->ph) + 0.3f * sinf(7 * s->ph));
}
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
static ld_tone_t tone_case(float f1, float f2, int on_ms, int off_ms, int total_ms, int sp)
{
    static line_dsp_t d; line_dsp_init(&d); sp_t s = {0}; int t = 0; ld_tone_t r = LD_TONE_NONE; int16_t z[80] = {0}, b[80]; seed = 3;
    for (int fr = 0; fr < total_ms / 10; fr++)
    {
        for (int i = 0; i < 80; i++, t++)
        {
            bool on = on_ms && (t / 8) % (on_ms + off_ms) < on_ms;
            float v = on ? 2500 * sinf(6.283185f * fmodf(f1 * t / 8000.0f, 1)) + (f2 > 0 ? 2500 * sinf(6.283185f * fmodf(f2 * t / 8000.0f, 1)) : 0) : 0;
            if (sp) v += speech(&s, 5000);
            b[i] = (int16_t)(v + 15 * rnd());
        }
        line_dsp_from_line(&d, b, z, 80); if (line_dsp_tone(&d) > LD_TONE_NONE && r != LD_TONE_BUSY) r = line_dsp_tone(&d);
    }
    return r;
}
static float tone_pow(const int16_t *x, int n, float f) { double c = 0, s = 0; for (int i = 0; i < n; i++) { c += x[i] * cos(6.283185307 * f * i / 8000); s += x[i] * sin(6.283185307 * f * i / 8000); } return (float)(2 * sqrt(c * c + s * s) / n); }

/* ---- call logic ---- */
static char lg[4000]; static bool hook_, aud_; static ph_call_t call_; static ph_led_t led_; static int pairs; static char dialled[64];
static void o_hook(bool h) { hook_ = h; } static void o_call(ph_call_t c) { call_ = c; } static void o_audio(bool a) { aud_ = a; }
static void o_dial(const char *s) { strcat(dialled, s); } static void o_pair(void) { pairs++; } static void o_led(ph_led_t l) { led_ = l; }
static const ph_ops_t ops = {o_hook, o_call, o_audio, o_dial, o_pair, o_led};
static phone_fsm_t F;
static void run(int ms, float ring_hz, bool key) { static float acc; for (int t = 0; t < ms; t += 10) { acc += ring_hz * 2 * 0.01f; int e = (int)acc; acc -= e; ph_tick(&F, e, key); } }
static void fresh(bool bt) { dialled[0] = 0; pairs = 0; aud_ = false; ph_init(&F, &ops); if (bt) ph_headset(&F, true); run(500, 0, 0); (void)lg; }

int main(void)
{
    int dl[] = {0, 80, 160, 240, 320, 400}; float el[] = {0, 0, 6, 0, 12, -1}, bd[] = {0, .08f, .08f, .15f, .08f, .08f}; for (int i = 0; i < 6; i++) echo_case(dl[i], el[i], bd[i]);
    CHECK(tone_case(450, 0, 350, 350, 6000, 0) == LD_TONE_BUSY, "busy tone China 450 Hz 0.35/0.35 s");
    CHECK(tone_case(425, 0, 500, 500, 6000, 0) == LD_TONE_BUSY, "busy tone Europe 425 Hz 0.5/0.5 s");
    CHECK(tone_case(400, 0, 375, 375, 6000, 0) == LD_TONE_BUSY, "busy tone UK 400 Hz 0.375 s");
    CHECK(tone_case(480, 620, 500, 500, 6000, 0) == LD_TONE_BUSY, "busy tone USA 480+620 Hz");
    CHECK(tone_case(480, 620, 250, 250, 6000, 0) == LD_TONE_BUSY, "fast busy USA 0.25/0.25 s");
    CHECK(tone_case(450, 0, 1000, 4000, 20000, 0) == LD_TONE_NONE, "ring-back tone is not taken as busy");
    CHECK(tone_case(450, 0, 5000, 0, 5000, 0) == LD_TONE_CONTINUOUS, "dial tone recognised as continuous");
    CHECK(tone_case(0, 0, 0, 1, 120000, 1) == LD_TONE_NONE, "2 minutes of speech: no false busy");
    {
        static line_dsp_t d; line_dsp_init(&d); static int16_t b[8000]; memset(b, 0, sizeof b); line_dsp_dial(&d, "5#"); for (int i = 0; i < 8000; i += 80) line_dsp_to_line(&d, b + i, 80);
        float l = tone_pow(b, 800, 770), h = tone_pow(b, 800, 1336), l2 = tone_pow(b + 1600, 800, 941), h2 = tone_pow(b + 1600, 800, 1477);
        CHECK(l > 6500 && h > 8300 && l2 > 6500 && h2 > 8300 && !line_dsp_dialling(&d), "DTMF digits 5 and # have the right frequencies");
        int16_t m = 0; for (int i = 0; i < 8000; i++) b[i] = (i / 8) & 1 ? 32767 : -32768; line_dsp_to_line(&d, b, 8000); for (int i = 200; i < 8000; i++) if (abs(b[i]) > m) m = abs(b[i]);
        CHECK(m <= 24576, "loud voice is limited before the phone line (peak %d of 32767)", m);
    }
    fresh(1); run(1000, 25, 0); CHECK(F.st == PH_RINGING && call_ == PH_CALL_INCOMING && !hook_, "25 Hz ringing -> headset rings, line not taken");
    run(4000, 0, 0); CHECK(F.st == PH_RINGING, "still ringing during the 4 s pause");
    ph_answer(&F); CHECK(hook_ && aud_ && call_ == PH_CALL_ACTIVE, "headset answers -> line taken, voice link opened");
    ph_audio(&F, true); run(60000, 0, 0); CHECK(F.st == PH_ACTIVE, "call stays up for 60 s");
    ph_hangup(&F); CHECK(!hook_ && !aud_ && call_ == PH_CALL_NONE, "headset hangs up -> line released"); run(1600, 0, 0); CHECK(F.st == PH_IDLE, "ready for the next call");
    fresh(1); run(1000, 25, 0); run(7000, 0, 0); CHECK(F.st == PH_IDLE && call_ == PH_CALL_NONE, "caller gives up -> headset stops ringing");
    fresh(1); run(3000, 5, 0); CHECK(F.st == PH_IDLE, "pulse dialling on the wired phone does not ring the headset");
    fresh(1); run(1000, 20, 0); CHECK(F.st == PH_RINGING, "20 Hz ringing (USA) accepted"); fresh(1); run(1000, 50, 0); CHECK(F.st == PH_RINGING, "50 Hz ringing accepted");
    fresh(1); run(1000, 25, 0); ph_hangup(&F); run(1000, 25, 0); CHECK(!hook_ && call_ == PH_CALL_NONE && F.st == PH_RELEASE, "reject: silent although the line still rings"); run(4000, 0, 0); run(1000, 25, 0); CHECK(call_ == PH_CALL_NONE, "reject: still silent on the next ring"); run(7000, 0, 0); CHECK(F.st == PH_IDLE, "reject: ready after the caller stops");
    fresh(1); run(1000, 25, 0); ph_answer(&F); ph_audio(&F, true); ph_line_tone(&F, true, false, 10); CHECK(!hook_, "busy tone -> hang up by itself");
    fresh(1); run(1000, 25, 0); ph_answer(&F); ph_audio(&F, true); ph_headset(&F, false); run(14000, 0, 0); CHECK(hook_, "headset lost: line kept 14 s"); run(2000, 0, 0); CHECK(!hook_, "headset lost for 15 s -> line released");
    fresh(1); run(1000, 25, 0); ph_answer(&F); ph_audio(&F, true); ph_headset(&F, false); run(5000, 0, 0); aud_ = false; ph_headset(&F, true); CHECK(hook_ && aud_, "headset returns in time -> call continues");
    fresh(1); CHECK(ph_dial(&F, "10086") && hook_ && call_ == PH_CALL_DIALING, "dial from headset -> line taken"); run(3000, 0, 0); CHECK(!dialled[0], "digits wait for the voice link"); ph_audio(&F, true); run(1500, 0, 0); CHECK(!strcmp(dialled, "10086") && call_ == PH_CALL_ACTIVE, "digits are sent"); ph_dtmf(&F, '1'); CHECK(!strcmp(dialled, "100861"), "extra key during the call");
    fresh(1); run(1000, 25, 0); CHECK(!ph_dial(&F, "1"), "cannot dial while ringing");
    fresh(1); run(100, 0, 1); run(50, 0, 0); CHECK(hook_ && call_ == PH_CALL_ACTIVE, "button: move the call to the headset"); ph_audio(&F, true); run(100, 0, 1); run(50, 0, 0); CHECK(!hook_, "button again: hang up");
    fresh(0); run(100, 0, 1); run(50, 0, 0); CHECK(!hook_, "button without headset does not take the line"); run(3500, 0, 1); CHECK(pairs == 1 && led_ == PH_LED_FAST, "hold 3 s: pairing"); run(50, 0, 0); CHECK(!hook_, "releasing the long press does nothing else");
    fresh(0); run(1000, 25, 0); CHECK(F.st == PH_RINGING && !hook_, "ringing without headset leaves the wired phone alone"); ph_headset(&F, true); CHECK(call_ == PH_CALL_INCOMING, "headset connects while ringing -> it rings");
    printf("\n%d checks, %d failed\n", checks, fails); return fails != 0;
}
