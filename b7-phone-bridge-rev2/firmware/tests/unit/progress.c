/* answer detection: the real line_dsp + progress with generated line signals */
#include "t.h"
#include "line_dsp.h"
#include "progress.h"
#include "b7_config.h"
static progress_t P; static line_dsp_t D; static int ms; static float phase; static sp_t nearsp, farsp; static float noise_db = -62, echo_g = 0.25f; static int t_alert, t_ans; static bool busy;
typedef struct { float f1, f2, lvl; int on, off, on2, off2; } cad_t;
static const cad_t CN = {450, 0, -20, 1000, 4000, 0, 0}, US = {440, 480, -23, 2000, 4000, 0, 0}, EU = {425, 0, -20, 1000, 4000, 0, 0}, UK = {400, 450, -23, 400, 200, 400, 2000}, AU = {425, 0, -22, 400, 200, 400, 2000};
static void go_(int len, const cad_t *c, int t0, float voice_db, float far_db, bool pol)   /* len ms; c = tone cadence from t0; voice of the called person; the user speaks */
{
    for (int t = 0; t < len; t += 5, ms += 5)
    {
        int16_t nr[40], fr[40]; float a = 32767 * powf(10, noise_db / 20), v = 32767 * powf(10, voice_db / 20) * 2.2f, u = 32767 * powf(10, far_db / 20) * 2.2f; bool on = false;
        if (c) { int per = c->on + c->off + c->on2 + c->off2, x = (t + t0) % per; on = x < c->on || (c->on2 && x >= c->on + c->off && x < c->on + c->off + c->on2); }
        for (int i = 0; i < 40; i++) { float y = a * gauss(); if (on) { float l = 32767 * powf(10, c->lvl / 20) * 1.41f / (c->f2 > 0 ? 1.41f : 1); y += l * sinf(PI2f * fmodf(c->f1 * phase, 1)) + (c->f2 > 0 ? l * sinf(PI2f * fmodf(c->f2 * phase, 1)) : 0); } phase += 1 / 8000.f; if (phase > 100) phase -= 100; if (voice_db > -90) y += speech(&nearsp, v); float x = far_db > -90 ? speech(&farsp, u) : 0; fr[i] = sat16(x); nr[i] = sat16(y + echo_g * x); }
        uint32_t b = D.blocks; line_dsp_from_line(&D, nr, fr, 40); pg_tick(&P, pol, 5); if (D.blocks != b) pg_block(&P, D.tone_on, D.blk_db, D.blk_far_db);
        if (P.st == PG_RINGBACK && t_alert < 0) t_alert = ms; if (P.st == PG_ANSWERED && t_ans < 0) t_ans = ms; if (line_dsp_tone(&D) == LD_TONE_BUSY) busy = true;
    }
}
static void begin(bool pol, bool known) { line_dsp_init(&D); memset(&P, 0, sizeof P); P.pol_known = known; pg_start(&P, pol); ms = 0; t_alert = t_ans = -1; busy = false; phase = 0; memset(&nearsp, 0, sizeof nearsp); memset(&farsp, 0, sizeof farsp); nearsp.hz = 205; seed = 5; }
#define Q -100
int main(void)
{
    struct { const cad_t *c; const char *n; } k[] = {{&CN, "China"}, {&US, "USA"}, {&EU, "Europe"}, {&UK, "UK"}, {&AU, "Australia"}};
    for (int i = 0; i < 5; i++)
    {
        begin(false, false); go_(1500, 0, 0, Q, Q, false); int t0 = ms; go_(21000, k[i].c, 0, Q, Q, false); CHECK(t_alert > t0 && t_alert - t0 < 2100 && t_ans < 0, "%s: ring-back seen after %d ms, 21 s of ringing is not an answer", k[i].n, t_alert - t0);
        int t1 = ms; go_(3000, 0, 0, -28, Q, false); CHECK(P.why == PG_BY_VOICE && t_ans - t1 < 1500, "%s: called person says hello -> answered after %d ms", k[i].n, t_ans - t1);
        begin(false, false); go_(1500, 0, 0, Q, Q, false); go_(16000, k[i].c, 0, Q, Q, false); t1 = ms; go_(9000, 0, 0, Q, Q, false); CHECK(P.why == PG_BY_TONE_END && t_ans - t1 < 6500, "%s: called person says nothing -> answered %d ms after the last tone", k[i].n, t_ans - t1);
    }
    begin(false, false); go_(1500, 0, 0, Q, Q, false); go_(16500, &CN, 0, Q, Q, false); int t1 = ms; go_(300, 0, 0, Q, Q, true); CHECK(P.why == PG_BY_POLARITY && t_ans - t1 <= 110 && P.pol_known, "polarity change -> answered after %d ms, line remembered", t_ans - t1);
    begin(true, false); go_(4000, &CN, 0, Q, Q, true); go_(60, &CN, 4000, Q, Q, false); go_(2000, &CN, 4060, Q, Q, true); CHECK(t_ans < 0 && !P.pol_known, "polarity disturbance of 60 ms is ignored");
    begin(false, true); go_(12000, 0, 0, -28, Q, false); CHECK(t_ans < 0, "line with polarity signal: 12 s of music or announcement is not an answer"); go_(300, 0, 0, -28, Q, true); CHECK(P.why == PG_BY_POLARITY, "      the polarity change is");
    begin(false, true); go_(60000, 0, 0, -28, Q, false); CHECK(P.why == PG_BY_VOICE && !P.pol_known, "line has lost the polarity signal: long talk -> answered after %d s, back to the other rules", t_ans / 1000);
    begin(false, false); go_(800, 0, 0, Q, Q, false); go_(6000, 0, 0, -28, Q, false); CHECK(P.why == PG_BY_VOICE && t_ans < 5000, "answered at once, without ring-back tone: %d ms", t_ans);
    begin(false, false); go_(40000, 0, 0, Q, Q, false); CHECK(P.why == PG_BY_TIME && abs(t_ans - ANSWER_UNKNOWN_S * 1000) < 100, "nothing at all: counts as answered after %d s", t_ans / 1000);
    begin(false, false); go_(1500, 0, 0, Q, Q, false); go_(16000, &CN, 0, Q, -25, false); CHECK(t_ans < 0, "user talks while it rings (echo -12 dB): not an answer");
    begin(false, false); go_(1500, 0, 0, Q, Q, false); echo_g = 0.7f; go_(16000, &CN, 0, Q, -25, false); echo_g = 0.25f; CHECK(t_ans < 0, "      also with a strong echo (-3 dB)");
    begin(false, false); go_(1500, 0, 0, Q, Q, false); noise_db = -48; go_(21000, &CN, 0, Q, Q, false); noise_db = -62; CHECK(t_ans < 0, "noisy line (-48 dBFS): 21 s of ringing is not an answer");
    static const cad_t B1 = {450, 0, -20, 350, 350, 0, 0}, B2 = {425, 0, -20, 500, 500, 0, 0}, B3 = {480, 620, -24, 500, 500, 0, 0}; const cad_t *b[] = {&B1, &B2, &B3};
    for (int i = 0; i < 3; i++) { begin(false, false); go_(1500, 0, 0, Q, Q, false); while (!busy && ms < 9000) go_(100, b[i], ms - 1500, Q, Q, false); CHECK(busy && t_ans < 0, "called person is busy (%d): recognised after %d ms, not taken as answer", i + 1, ms - 1500); }
    END("answer detection");
}
