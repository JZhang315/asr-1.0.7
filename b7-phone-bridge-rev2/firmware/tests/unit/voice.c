/* 8 / 16 kHz filters and the voice path */
#include "t.h"
#include "voice.h"
#include "rate.h"
#include "line_dsp.h"
#include "b7_config.h"
static double lev(const float *x, int n, double f, double fs) { double c = 0, s = 0; for (int i = 0; i < n; i++) { double w = .5 - .5 * cos(6.283185307 * i / n); c += w * x[i] * cos(6.283185307 * f * i / fs); s += w * x[i] * sin(6.283185307 * f * i / fs); } return 20 * log10(4 * sqrt(c * c + s * s) / n + 1e-9); }
static double down(double f) { rate_down_t d = {0}; double e = 0; for (int i = 0; i < 6000; i++) { float o = rate_down2(&d, (float)sin(6.283185307 * fmod(f * 2 * i / 16000, 1)), (float)sin(6.283185307 * fmod(f * (2 * i + 1) / 16000, 1))); if (i >= 2000) e += o * o; } return 10 * log10(e / 2000 + 1e-12); }
int main(void)
{
    rate_init(); CHECK(fabs(down(300)) < .1 && fabs(down(1000)) < .1 && fabs(down(3400)) < 1, "16 -> 8 kHz: voice band flat (300: %.2f, 1000: %.2f, 3400 Hz: %.2f dB)", down(300), down(1000), down(3400));
    CHECK(down(4600) < -35 && down(5000) < -55 && down(7700) < -55, "16 -> 8 kHz: 4.6 kHz %.0f, 5 kHz %.0f, 7.7 kHz %.0f dB", down(4600), down(5000), down(7700));
    { rate_up_t u = {0}; static float o[16384]; for (int i = 0; i < 8192; i++) rate_up2(&u, sinf(PI2f * fmodf(1000 * i / 8000.f, 1)), o + 2 * i); double a = lev(o + 4096, 8000, 1000, 16000), b = lev(o + 4096, 8000, 7000, 16000); CHECK(fabs(a) < .1 && b < -55, "8 -> 16 kHz: 1 kHz %.2f dB, mirror at 7 kHz %.0f dB", a, b); }
    int sizes[] = {30, 60, 120, 160, 240};
    for (int r = 8000; r <= 16000; r += 8000) for (int z = 0; z < 5; z++)
    {
        int n = sizes[z], N = r * 3; static int16_t in[960], ref[960], o[960], p[960]; static float a[48960], b[48960]; voice_init(); voice_line(true); seed = 2;
        for (int i = 0; i + n <= N; i += n)
        {
            for (int k = 0; k < n; k++) { p[k] = 10000 * sinf(PI2f * fmodf(1000.f * ((i + k) % r) / r, 1)); in[k] = 4000 * sinf(PI2f * fmodf(600.f * ((i + k) % r) / r, 1)) + 5 * gauss(); ref[k] = 0; }
            voice_to_line(p, n, r); voice_from_line(in, ref, o, n, r); for (int k = 0; k < n; k++) { a[i + k] = p[k] / 32768.f; b[i + k] = o[k] / 32768.f; }
        }
        double x = lev(a + r, r, 1000, r), y = lev(b + r, r, 600, r); CHECK(fabs(x - 20 * log10(10000 / 32768.)) < .3 && fabs(y - (20 * log10(4000 / 32768.) + LINE_RX_DIG_DB)) < .5, "%d kHz, blocks of %d: to line %.1f dB, from line %.1f dB", r / 1000, n, x, y);
    }
    { static int16_t ref[160], in[160], o[160], h[1024]; static int hp; sp_t s = {0}; double ei = 0, eo = 0; float last = 0; voice_init(); voice_line(true); seed = 7; for (int f = 0; f < 1000; f++) { for (int i = 0; i < 160; i += 2) { float v = speech(&s, 5000); ref[i] = sat16((last + v) / 2); ref[i + 1] = sat16(v); last = v; } voice_to_line(ref, 160, 16000); for (int i = 0; i < 160; i++) { h[hp & 1023] = ref[i]; in[i] = sat16(.4f * h[(hp - 320) & 1023] + .15f * h[(hp - 323) & 1023] + 3 * rnd()); hp++; } voice_from_line(in, ref, o, 160, 16000); if (f > 700) for (int i = 0; i < 160; i++) { ei += (double)in[i] * in[i]; eo += (double)o[i] * o[i]; } } double r = 10 * log10(ei / (eo + 1)) + LINE_RX_DIG_DB; CHECK(r > 25, "echo canceller at 16 kHz removes %.1f dB", r); }
    { static float a[16000]; int16_t p[160]; voice_init(); voice_line(true); voice_dial("5"); for (int i = 0; i < 16000; i += 160) { memset(p, 0, sizeof p); voice_to_line(p, 160, 16000); for (int k = 0; k < 160; k++) a[i + k] = p[k] / 32768.f; } double l = lev(a + 160, 1280, 770, 16000), h = lev(a + 160, 1280, 1336, 16000); CHECK(fabs(l - 20 * log10(.22)) < 1 && fabs(h - 20 * log10(.28)) < 1 && !voice_dialling(), "dialling at 16 kHz: key 5 at %.1f and %.1f dB", l, h); }
    { int16_t p[80], o[80]; for (int i = 0; i < 80; i++) p[i] = o[i] = 1000; voice_init(); voice_to_line(p, 80, 8000); voice_from_line(p, p, o, 80, 8000); int z = 0; for (int i = 0; i < 80; i++) z += p[i] != 0 || o[i] != 0; CHECK(!z, "line not taken: silence in both directions"); }
    END("voice path");
}
