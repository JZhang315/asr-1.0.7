/* tones and dialling, same tests as Rev H */
#include "t.h"
#include "line_dsp.h"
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

int main(void)
{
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
    CHECK(tone_case(400, 450, 400, 200, 700, 0) == LD_TONE_NONE, "UK ring-back pair is not busy after one ring");
    END("tones and dialling");
}
