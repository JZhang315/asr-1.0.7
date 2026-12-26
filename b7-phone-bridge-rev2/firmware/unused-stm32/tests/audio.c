/* filters, converter path, rings and clock correction */
#include "t.h"
#include "audio.h"
#include "rate.h"
#include "line_dsp.h"
#include "b7_config.h"
static uint16_t la[AUDIO_BLOCK], ca[AUDIO_BLOCK], dp[AUDIO_BLOCK], dn[AUDIO_BLOCK];
static double lev(const float *x, int n, double f, double fs) { double c = 0, s = 0; for (int i = 0; i < n; i++) { double w = .5 - .5 * cos(6.283185307 * i / n); c += w * x[i] * cos(6.283185307 * f * i / fs); s += w * x[i] * sin(6.283185307 * f * i / fs); } return 20 * log10(4 * sqrt(c * c + s * s) / n + 1e-9); }
static float down(float f) { dec64_t d = {0}; float o[2000], in[8]; int t = 0; for (int i = 0; i < 2000; i++) { for (int k = 0; k < 8; k++, t++) in[k] = (float)sin(6.283185307 * fmod((double)f * t / 64000, 1)); o[i] = rate_down8(&d, in); } double e = 0; for (int i = 1000; i < 2000; i++) e += o[i] * o[i]; return 10 * log10(e / 500 + 1e-12); }
int main(void)
{
    rate_init(); CHECK(fabsf(down(300)) < .1f && fabsf(down(1000)) < .1f && fabsf(down(3400)) < .6f, "64 -> 8 kHz: voice band flat (300: %.2f, 1000: %.2f, 3400 Hz: %.2f dB)", down(300), down(1000), down(3400));
    CHECK(down(5000) < -65 && down(7700) < -65 && down(15000) < -65 && down(31000) < -65, "64 -> 8 kHz: 5 kHz %.0f dB, 7.7 kHz %.0f dB, 15 kHz %.0f dB", down(5000), down(7700), down(15000));
    { int64_up_t u = {0}; static float o[32768]; for (int i = 0; i < 4096; i++) rate_up8(&u, sinf(PI2f * 1000 * i / 8000.f), o + 8 * i); double a = lev(o + 4096, 16384, 1000, 64000), b = lev(o + 4096, 16384, 7000, 64000), c = lev(o + 4096, 16384, 9000, 64000); CHECK(fabs(a) < .1 && b < -65 && c < -65, "8 -> 64 kHz: 1 kHz %.2f dB, images %.0f and %.0f dB", a, b, c); }
    { int16_up_t u = {0}; dec16_t d = {0}; double e = 0; for (int i = 0; i < 4000; i++) { float o[2]; rate_up2(&u, sinf(PI2f * 1000 * i / 8000.f), o); float r = rate_down2(&d, o[0], o[1]); if (i > 1000) e += r * r; } CHECK(fabs(10 * log10(e / 3000 * 2)) < .1, "8 -> 16 -> 8 kHz: 1 kHz stays at 0 dB"); }

    /* whole path, no echo: 1 kHz from the watch to the DAC, 600 Hz from the line to the watch */
    audio_init(); audio_line(true); audio_bt_start(16000); static float dac[AUDIO_BLOCK * 1400], w[16000 * 7]; int nd = 0, nw = 0, tb = 0; long ta = 0;
    for (int b = 0; b < 1400; b++)
    {
        for (int i = 0; i < AUDIO_BLOCK; i++, ta++) la[i] = 32768 + 4000 * sinf(PI2f * fmodf(600.f * (ta % 64000) / 64000, 1)) + 20 * gauss();
        audio_block(la, ca, 1, dp, dn, 1); for (int i = 0; i < AUDIO_BLOCK; i++) dac[nd++] = (dp[i] - dn[i]) / 4096.f;
        while (tb * 120 < (b + 1) * 80) { int16_t p[120]; for (int i = 0; i < 120; i++) p[i] = 10000 * sinf(PI2f * fmodf(1000.f * ((tb * 120 + i) % 16000) / 16000, 1)); audio_bt_in(p, 120); audio_bt_out(p, 120); for (int i = 0; i < 120 && nw < 16000 * 7; i++) w[nw++] = p[i] / 32768.f; tb++; }
    }
    double a1 = lev(dac + nd - 64000, 64000, 1000, 64000), a2 = lev(w + nw - 16000, 16000, 600, 16000); CHECK(fabs(a1 - 20 * log10(10000 / 32768.)) < .5, "voice link -> DAC (P-N): 1 kHz at %.1f dB of full scale", a1);
    CHECK(fabs(a2 - (20 * log10(4000 / 32768.) + LINE_RX_DIG_DB)) < 1.0, "ADC -> voice link: 600 Hz at %.1f dB (with %.0f dB gain)", a2, LINE_RX_DIG_DB);
    { double e = 0, t = 0; for (int i = nd - 64000; i < nd; i++) t += dac[i] * dac[i]; e = 10 * log10(t / 64000 * 2) - a1; CHECK(fabs(e) < .1, "DAC signal is clean (all other parts together %.2f dB)", e); }

    /* clocks of the board and of Bluetooth differ: the correction must hold the rings */
    for (int c = 0; c < 4; c++)
    {
        double ppm = (double[]){40, -40, 100, 0}[c]; int rate = c == 3 ? 8000 : 16000, fr = c == 3 ? 60 : 120; audio_init(); audio_line(true); audio_bt_start(rate); double t_bt = 0.004, t = 0; uint32_t u0 = 0, o0 = 0, u, o; int f, fmin = 99, fmax = 0; float trim = 0; seed = 3; bool part = false;
        for (int i = 0; i < AUDIO_BLOCK; i++) la[i] = 32768;
        for (long b = 0; b < 200 * 120; b++)       /* 2 minutes */
        {
            t += 0.005 * (1 + (ppm + -trim) * 1e-6); while (t_bt + 0.002 * (rnd() + 1) < t) { int16_t p[120] = {0}; audio_bt_in(p, fr); audio_bt_out(p, fr); t_bt += 0.0075; }
            audio_block(la, ca, 1, dp, dn, 1); trim = audio_trim_ppm(); if (b == 200 * 20) { audio_stats(&u0, &o0, &f); part = true; } if (part) { audio_stats(&u, &o, &f); if (f < fmin) fmin = f; if (f > fmax) fmax = f; }
        }
        CHECK(u == u0 && o == o0 && fmin >= 5 && fmax < 60, "clock error %+.0f ppm, %d kHz: no gap in 100 s, buffer %d to %d ms, correction %+.0f ppm", ppm, rate / 1000, fmin, fmax, trim);
    }
    { double t = 0; audio_init(); audio_line(true); audio_dial("5"); nd = 0; for (int b = 0; b < 40; b++) { audio_block(la, ca, 1, dp, dn, 1); for (int i = 0; i < AUDIO_BLOCK; i++) dac[nd++] = (dp[i] - dn[i]) / 4096.f; } for (int i = 0; i < 4096; i++) t = fmax(t, fabs(dac[i])); double r = lev(dac + 640, 5120, 770, 64000), h = lev(dac + 640, 5120, 1336, 64000); CHECK(fabs(r - 20 * log10(.22)) < 1 && fabs(h - 20 * log10(.28)) < 1 && t < .55 && !audio_dialling(), "dialling without a voice link: key 5 at %.1f and %.1f dB", r, h); }
    { char num[24]; audio_init(); CHECK(audio_caller(num) == CID_NONE, "on-hook: caller number receiver is on, nothing yet"); for (int i = 0; i < AUDIO_BLOCK; i++) la[i] = ca[i] = 32768; audio_block(la, ca, 1, dp, dn, 1); int bad = 0; for (int i = 0; i < AUDIO_BLOCK; i++) bad += abs(dp[i] - 2048) > 1 || dp[i] + dn[i] != 4096; CHECK(!bad, "on-hook: DAC halves rest in the middle"); }
    END("audio path");
}
