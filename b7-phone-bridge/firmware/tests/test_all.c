/* PC tests: gcc -O2 -I../src test_all.c ../src/line_dsp.c ../src/phone_fsm.c ../src/battery.c ../src/numbers.c -lm */
#include "line_dsp.h"
#include "phone_fsm.h"
#include "battery.h"
#include "numbers.h"
#include "b7_config.h"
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
static int offs; static void o_off(void) { offs++; } static int redials; static void o_redial(void) { redials++; }
static const ph_ops_t ops = {o_hook, o_call, o_audio, o_dial, o_pair, o_led, o_off, o_redial};
static phone_fsm_t F;
static void run(int ms, float ring_hz, bool key) { static float acc; for (int t = 0; t < ms; t += 10) { acc += ring_hz * 2 * 0.01f; int e = (int)acc; acc -= e; ph_tick(&F, e, key); } }
static void fresh(bool bt) { dialled[0] = 0; pairs = offs = redials = 0; aud_ = hook_ = false; call_ = PH_CALL_NONE; ph_init(&F, &ops); if (bt) ph_headset(&F, true); run(500, 0, 0); (void)lg; }

/* ---- battery: a simple lithium cell (voltage curve + inner resistance), the charger of the chip, and the board as load ---- */
static void numbers_tests(void)
{
    static numbers_t n; char o[32], t[8]; memset(&n, 0xA5, sizeof n); numbers_check(&n); CHECK(!numbers_line(&n, n.e[0].digits, o, sizeof o), "numbers: damaged or empty memory -> empty list");
    CHECK(numbers_add(&n, "13800138000", true) && numbers_line(&n, n.e[0].digits, o, sizeof o) && !strcmp(o, LINE_PREFIX CALLBACK_PREFIX "13800138000"), "numbers: caller is remembered and can be called back: %s", o);
    CHECK(!numbers_add(&n, "13800138000", true) && !numbers_add(&n, "12", true) && !numbers_add(&n, "", true), "numbers: same number again or too short -> nothing to store");
    numbers_add(&n, "13800138000", false); CHECK(n.e[0].caller && !n.e[1].digits[0], "numbers: calling back keeps the mark \"caller\" (for the prefix)"); numbers_line(&n, "13800138000", o, sizeof o); CHECK(!strcmp(o, LINE_PREFIX CALLBACK_PREFIX "13800138000"), "numbers: tapped in the call log of the headset -> same prefix as calling back");
    numbers_add(&n, "5551234", false); CHECK(numbers_line(&n, n.e[0].digits, o, sizeof o) && !strcmp(o, LINE_PREFIX "5551234") && numbers_line(&n, n.e[1].digits, o, sizeof o) && strstr(o, "13800138000"), "numbers: newest first");
    numbers_add(&n, "13800138000", true); CHECK(strstr(n.e[0].digits, "138") && !strcmp(n.e[1].digits, "5551234") && !n.e[2].digits[0], "numbers: an old number moves to the top, no doubles");
    { numbers_t c = n; numbers_check(&c); CHECK(!memcmp(&c, &n, sizeof n), "numbers: list survives switching off"); c.e[1].digits[2] ^= 1; numbers_check(&c); CHECK(!c.e[0].digits[0], "numbers: damaged list is not used"); }
    for (int i = 0; i < 15; i++) { sprintf(t, "%d", 7000 + i); numbers_add(&n, t, true); } CHECK(!strcmp(n.e[0].digits, "7014") && !strcmp(n.e[NUM_COUNT - 1].digits, "7005"), "numbers: keeps the last %d", NUM_COUNT);
    numbers_add(&n, "+8613800138000", true); CHECK(numbers_line(&n, n.e[0].digits, o, sizeof o) && !strcmp(o, LINE_PREFIX INTL_PREFIX "8613800138000"), "numbers: + becomes the international prefix: %s", o);
    CHECK(numbers_add(&n, "123456789012345678901234", true) && !numbers_line(&n, n.e[0].digits, o, 20) && numbers_line(&n, n.e[0].digits, o, sizeof o) && !numbers_add(&n, "1234567890123456789012345", true), "numbers: longest number fits, too long is refused");
    /* button */
    fresh(1); run(100, 0, 1); run(150, 0, 0); run(100, 0, 1); run(50, 0, 0); CHECK(redials == 1 && !hook_, "button: two short presses -> call the newest number"); run(1000, 0, 0); CHECK(redials == 1 && !hook_, "      only once");
    CHECK(ph_dial(&F, "5551234") && hook_ && call_ == PH_CALL_DIALING, "      line is taken"); ph_audio(&F, true); run(1500, 0, 0); CHECK(!strcmp(dialled, "5551234"), "      number is dialled");
    fresh(1); run(100, 0, 1); run(100, 0, 0); run(600, 25, 0); CHECK(F.st == PH_RINGING && !hook_, "button: call comes in just after one press -> not answered by accident");
    fresh(0); run(100, 0, 1); run(150, 0, 0); run(100, 0, 1); run(500, 0, 0); CHECK(!redials && !hook_, "button: two presses without headset do nothing");
}
static battery_t B; static int chg_ma, empties; static float soc, cap, rin, cv = BAT_FULL_MV, vmax, adc_err; static long kicks;
static void o_charge(int ma) { chg_ma = ma; kicks++; } static void o_empty(void) { empties++; }
static const bat_ops_t bops = {o_charge, o_empty};
static float ocv(float s) { static const float v[] = {2500, 3300, 3480, 3580, 3640, 3690, 3750, 3830, 3920, 4040, 4200}; if (s <= 0) return 2500 + 20000 * s; if (s >= 1) return 4200 + 2000 * (s - 1); int i = (int)(s * 10); return v[i] + (v[i + 1] - v[i]) * (s * 10 - i); }
static void cell(float s, float c, float r) { soc = s; cap = c; rin = r; vmax = adc_err = 0; empties = 0; kicks = 0; cv = BAT_FULL_MV; chg_ma = 0; bat_init(&B, &bops); }
static float vbat; static void sim(long sec, bool usb, float load)       /* load in mA; the cell takes what the board does not use */
{
    for (long t = 0; t < sec; t++)
    {
        float i = (usb && chg_ma ? chg_ma : 0) - load; vbat = ocv(soc) + i * rin; if (i > 0 && vbat > cv) { i = (cv - ocv(soc)) / rin; if (i < -load) i = -load; vbat = ocv(soc) + i * rin; }
        soc += i / cap / 3600; if (vbat > vmax) vmax = vbat; bat_tick(&B, (uint32_t)(vbat * (1 + adc_err)), usb);
    }
}
static void battery_tests(void)
{
    cell(.5f, 800, .15f); sim(5, 0, 25); CHECK(B.st == BAT_DISCHARGE && !chg_ma && bat_can_start(&B) && !B.low, "battery: half full, no USB -> runs, charger off");
    sim(5, 1, 25); CHECK(B.st == BAT_CHARGE && chg_ma == BAT_CHARGE_MA && bat_can_start(&B), "battery: USB in -> charges with %d mA", BAT_CHARGE_MA);
    sim(6 * 3600, 1, 25); CHECK(B.st == BAT_HOLD && vmax <= BAT_FULL_MV + 1, "battery: full after charging, never above %.0f mV (%.0f %% of 800 mAh)", vmax, soc * 100);
    { float s0 = soc; kicks = 0; sim(30 * 24 * 3600L, 1, 25); CHECK(B.st == BAT_HOLD && chg_ma && !kicks && fabsf(soc - s0) < .05f, "battery: 30 days on USB -> stays full, no charge cycles (%.0f %%)", soc * 100); }
    chg_ma = 0; sim(12 * 3600, 1, 25); { bool restarted = chg_ma > 0; sim(6 * 3600, 1, 25); CHECK(restarted && B.st == BAT_HOLD, "battery: charger stopped by itself -> started again"); }
    sim(5, 0, 25); CHECK(B.st == BAT_DISCHARGE && !chg_ma, "battery: USB out -> charger off");
    { long h = 0; while (!empties && h < 500) { sim(360, 0, 25); h++; } CHECK(empties == 1 && vbat > 3150 && vbat < 3320, "battery: empty after %.1f h at 25 mA -> switches off once at %.0f mV", h / 10.0, vbat); }
    cell(.115f, 800, .15f); sim(20, 0, 25); CHECK(B.low && !empties, "battery: low warning at %.0f mV", B.mv * 1.0);
    cell(.16f, 800, .5f); { float lowest = 9999; sim(60, 0, 25); for (int k = 0; k < 30; k++) { sim(2, 0, 300); if (vbat < lowest) lowest = vbat; sim(8, 0, 40); } CHECK(!empties && lowest < BAT_EMPTY_MV, "battery: old cell, short dips to %.0f mV do not switch the board off", lowest); }
    cell(.02f, 800, .2f); sim(5, 1, 10); CHECK(B.st == BAT_PRE && chg_ma == BAT_PRE_MA && !bat_can_start(&B), "battery: very empty (%.0f mV) -> small current, Bluetooth waits", vbat);
    sim(3 * 3600, 1, 10); CHECK(B.st == BAT_CHARGE && bat_can_start(&B), "battery: recovers -> normal charging, Bluetooth starts");
    cell(.03f, 800, .2f); sim(15, 0, 5); CHECK(empties == 1 && !bat_can_start(&B), "battery: empty and no USB -> does not start, switches off");
    cell(-.02f, 1e9f, .1f); sim(3 * 3600, 1, 10); CHECK(B.st == BAT_FAULT && !chg_ma, "battery: dead cell -> charger off after %d h", BAT_PRE_MAX_S / 3600);
    cell(.5f, 1e9f, .1f); sim(13 * 3600, 1, 10); CHECK(B.st == BAT_FAULT && !chg_ma, "battery: never gets full -> charger off after %d h", BAT_CHARGE_MAX_S / 3600);
    sim(5, 0, 10); sim(5, 1, 10); CHECK(B.st == BAT_CHARGE, "battery: USB out and in again -> tries again");
    cell(.9f, 800, .15f); cv = 4500; sim(8 * 3600, 1, 0); CHECK(B.st == BAT_FAULT && !chg_ma && vmax < 4300, "battery: charger does not stop at the set voltage -> software stops it at %.0f mV", vmax);
    for (int s = -1; s <= 1; s += 2) { cell(.3f, 1200, .15f); adc_err = s * .02f; sim(11 * 3600, 1, 30); CHECK(B.st == BAT_HOLD, "battery: 1200 mAh, voltage measured %d %% wrong -> still gets full", s * 2); }
}

int main(void)
{
    int dl[] = {0, 80, 160, 240, 320, 400}; float el[] = {0, 0, 6, 0, 12, -1}, bd[] = {0, .08f, .08f, .15f, .08f, .08f}; for (int i = 0; i < 6; i++) echo_case(dl[i], el[i], bd[i]);
    weak_echo_case(20, 1500); weak_echo_case(35, 5000); weak_echo_case(45, 5000); weak_echo_case(45, 1500);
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
    fresh(1); run(100, 0, 1); run(50, 0, 0); CHECK(!hook_, "button: waits for a possible second press"); run(450, 0, 0); CHECK(hook_ && call_ == PH_CALL_ACTIVE && !redials, "button: move the call to the headset"); ph_audio(&F, true); run(100, 0, 1); run(50, 0, 0); CHECK(!hook_, "button again: hang up");
    fresh(0); run(100, 0, 1); run(50, 0, 0); CHECK(!hook_, "button without headset does not take the line"); run(3500, 0, 1); CHECK(pairs == 0 && led_ == PH_LED_FAST, "hold 3 s: light blinks fast"); run(50, 0, 0); CHECK(pairs == 1 && !hook_ && led_ == PH_LED_FAST, "let go: pairing");
    fresh(1); run(6500, 0, 1); CHECK(offs == 1 && led_ == PH_LED_OFF, "hold 6 s: switch off"); run(1000, 0, 1); run(50, 0, 0); CHECK(offs == 1 && pairs == 0 && !hook_, "      only once, and the headset is not forgotten");
    fresh(1); run(1000, 25, 0); ph_answer(&F); ph_audio(&F, true); run(3500, 0, 1); run(50, 0, 0); CHECK(hook_ && pairs == 0, "hold 3 s during a call: nothing"); run(6500, 0, 1); CHECK(!hook_ && offs == 1, "hold 6 s during a call: line released, switch off"); run(50, 0, 0);
    fresh(0); run(1000, 25, 0); CHECK(F.st == PH_RINGING && !hook_, "ringing without headset leaves the wired phone alone"); ph_headset(&F, true); CHECK(call_ == PH_CALL_INCOMING, "headset connects while ringing -> it rings");
    /* caller number: the headset rings when the number is there, at the latest with the second ring */
    fresh(1); F.cid_wait = 5500; run(1000, 25, 0); CHECK(F.st == PH_RINGING && call_ == PH_CALL_NONE, "caller number: first ring, headset still waits"); run(1500, 0, 0); ph_caller(&F, true); run(20, 0, 0); CHECK(call_ == PH_CALL_INCOMING, "caller number: arrived -> headset rings"); ph_caller(&F, false);
    fresh(1); F.cid_wait = 5500; ph_caller(&F, true); run(600, 25, 0); CHECK(call_ == PH_CALL_INCOMING, "caller number: known before the first ring -> headset rings at once");
    fresh(1); F.cid_wait = 5500; run(1000, 25, 0); run(4000, 0, 0); CHECK(call_ == PH_CALL_NONE, "caller number: does not come"); run(600, 25, 0); CHECK(call_ == PH_CALL_INCOMING, "      -> headset rings with the second ring");
    fresh(1); F.cid_wait = 5500; run(1000, 25, 0); ph_answer(&F); CHECK(hook_ && call_ == PH_CALL_ACTIVE, "caller number: button answers while waiting for the number");
    fresh(1); F.cid_wait = 5500; for (int i = 0; i < 3; i++) { run(1000, 25, 0); run(7500, 0, 0); } run(600, 25, 0); CHECK(call_ == PH_CALL_INCOMING, "caller number: three calls without a number -> no more waiting");
    numbers_tests();
    battery_tests();
    printf("\n%d checks, %d failed\n", checks, fails); return fails != 0;
}
