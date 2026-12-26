/* caller number: generated FSK and DTMF signals with noise, level and timing errors */
#include "t.h"
#include "caller_id.h"
static int16_t s[8000 * 12]; static int n; static double ph;
static void quiet(float ms) { for (int i = 0; i < ms * 8; i++) s[n++] = 0; }
static void bit(int b, float mark, float space, float lvl, float *frac, float baud) { *frac += 8000 / baud; while (*frac >= 1) { ph += 6.283185307 * (b ? mark : space) / 8000; s[n++] = sat16(lvl * sinf((float)fmod(ph, 6.283185307))); *frac -= 1; } }
static void frame(int v, float m, float sp, float l, float *f, float bd) { bit(0, m, sp, l, f, bd); for (int i = 0; i < 8; i++) bit(v >> i & 1, m, sp, l, f, bd); bit(1, m, sp, l, f, bd); }
typedef struct { bool v23, sdmf; float db, off, baud, twist; int seize, marks; const char *num; int reason; bool bad; } fsk_t;
static void fsk(fsk_t c)
{
    float m = (c.v23 ? 1300 : 1200) * c.off, sp = (c.v23 ? 2100 : 2200) * c.off, l = 32767 * powf(10, c.db / 20), f = 0; uint8_t b[80]; int k = 0;
    if (c.sdmf) { b[k++] = 4; b[k++] = 0; memcpy(b + k, "12251430", 8); k += 8; } else { b[k++] = 0x80; b[k++] = 0; b[k++] = 1; b[k++] = 8; memcpy(b + k, "12251430", 8); k += 8; b[k++] = c.reason ? 4 : 2; b[k++] = c.reason ? 1 : strlen(c.num); }
    if (c.reason) b[k++] = c.reason; else { memcpy(b + k, c.num, strlen(c.num)); k += strlen(c.num); }
    if (!c.sdmf) { b[k++] = 7; b[k++] = 4; memcpy(b + k, "ANNA", 4); k += 4; }
    b[1] = k - 2; uint8_t x = 0; for (int i = 0; i < k; i++) x += b[i]; b[k++] = (uint8_t)(-x + c.bad);
    for (int i = 0; i < c.seize; i++) bit(i & 1, m, sp, l, &f, c.baud);
    for (int i = 0; i < c.marks; i++) bit(1, m, sp, l, &f, c.baud);
    for (int i = 0; i < k; i++) frame(b[i], m, sp, l, &f, c.baud);
    for (int i = 0; i < 4; i++) bit(1, m, sp, l, &f, c.baud);
}
static void dtmf(const char *d, float db, int on, int off, float twist, float ferr)
{
    static const float r[] = {697, 770, 852, 941}, c[] = {1209, 1336, 1477, 1633}; const char *keys = "123A456B789C*0#D"; float l = 32767 * powf(10, db / 20), h = l * powf(10, twist / 20);
    for (; *d; d++) { int k = (int)(strchr(keys, *d) - keys); for (int i = 0; i < on * 8; i++) { float v = l * sinf(PI2f * fmodf(r[k >> 2] * ferr * i / 8000, 1)) + h * sinf(PI2f * fmodf(c[k & 3] * ferr * i / 8000, 1)); s[n++] = sat16(v); } quiet(off); }
}
static void start(void) { n = 0; ph = 0; quiet(300); }
static cid_kind_t rx(char *num, float noise_db)     /* also adds noise; 40-sample blocks as in audio.c */
{
    static caller_id_t c; cid_kind_t k = CID_NONE, r; char t[24]; float g = 32767 * powf(10, noise_db / 20); cid_init(&c); num[0] = 0; quiet(900);
    for (int i = 0; i + 40 <= n; i += 40) { int16_t b[40]; for (int j = 0; j < 40; j++) b[j] = sat16(s[i + j] + g * gauss()); cid_feed(&c, b, 40); r = cid_get(&c, t); if (r) { k = r; strcpy(num, t); } }
    return k;
}
static bool ok(const char *want, float noise) { char num[24]; return rx(num, noise) == CID_NUMBER && !strcmp(num, want); }
#define N1 "13800138000"
int main(void)
{
    char num[24]; int good, all;
    fsk_t us = {false, false, -20, 1, 1200, 0, 300, 180, N1, 0, false};
    start(); fsk(us); CHECK(ok(N1, -70), "FSK Bell 202, multiple data message (China, USA)");
    fsk_t c = us; c.sdmf = true; c.num = "2025550143"; start(); fsk(c); CHECK(ok("2025550143", -70), "FSK Bell 202, single data message");
    c = us; c.v23 = true; c.num = "01632960001"; start(); fsk(c); CHECK(ok("01632960001", -70), "FSK V.23 (Europe)");
    c.sdmf = true; c.seize = 0; c.marks = 80; start(); fsk(c); CHECK(ok("01632960001", -70), "FSK V.23 without channel seizure");
    c = us; c.reason = 'P'; start(); fsk(c); CHECK(rx(num, -70) == CID_HIDDEN && !num[0], "number hidden by the caller (P)"); c.reason = 'O'; start(); fsk(c); CHECK(rx(num, -70) == CID_HIDDEN, "number not available (O)");
    c = us; c.bad = true; start(); fsk(c); CHECK(rx(num, -70) == CID_NONE, "wrong checksum -> no number shown");
    good = all = 0; for (float db = -44; db <= -4; db += 4) for (int v = 0; v < 2; v++) for (int k = 0; k < 5; k++) { c = us; c.v23 = v; c.db = db; start(); fsk(c); all++; good += ok(N1, db - 20); } CHECK(good == all, "FSK level -44 to -4 dBFS, noise 20 dB below: %d of %d right", good, all);
    good = all = 0; for (int k = 0; k < 40; k++) { c = us; c.v23 = k & 1; start(); fsk(c); all++; good += ok(N1, -20 - 13 - 3); } CHECK(good >= all * 95 / 100, "FSK with strong noise (13 dB below): %d of %d right", good, all);
    good = all = 0; for (float o = .985f; o < 1.016f; o += .015f) for (float bd = 1188; bd < 1213; bd += 12) for (int v = 0; v < 2; v++) { c = us; c.off = o; c.baud = bd; c.v23 = v; start(); fsk(c); all++; good += ok(N1, -45); } CHECK(good == all, "FSK frequency +-1.5 %%, speed +-1 %%: %d of %d right", good, all);
    { int wrong = 0, none = 0; for (int k = 0; k < 60; k++) { c = us; c.v23 = k & 1; start(); fsk(c); cid_kind_t r = rx(num, -20 - 3 - 6); if (r == CID_NONE) none++; else if (strcmp(num, N1)) wrong++; } CHECK(!wrong, "FSK destroyed by noise (6 dB): %d of 60 not decoded, %d wrong numbers", none, wrong); }
    const char *f[][2] = {{"D" N1 "C", "D...C (India, Taiwan, China)"}, {"A" N1 "C", "A...C (Brazil)"}, {"A" N1 "#", "A...# (Netherlands, Nordic countries)"}, {"D" N1 "#", "D...#"}, {N1 "C", "no start sign, C at the end"}, {"D" N1, "no end sign"}};
    for (int i = 0; i < 6; i++) { start(); dtmf(f[i][0], -20, 70, 70, 2, 1); CHECK(ok(N1, -60), "DTMF caller number %s", f[i][1]); }
    start(); dtmf("B10C", -20, 70, 70, 2, 1); CHECK(rx(num, -60) == CID_HIDDEN, "DTMF code B10: number hidden"); start(); dtmf("D1C", -20, 70, 70, 2, 1); CHECK(rx(num, -60) == CID_HIDDEN, "DTMF D1C: not available");
    start(); dtmf("13800138000", -10, 100, 100, 2, 1); CHECK(rx(num, -60) == CID_NONE, "somebody dials on the wired phone: not a caller number"); start(); dtmf("*21*5551234#", -10, 100, 100, 2, 1); CHECK(rx(num, -60) == CID_NONE, "      also with *21*...#");
    good = all = 0; for (float db = -40; db <= -8; db += 4) for (float tw = -5; tw < 6; tw += 5) for (int on = 45; on <= 100; on += 55) { start(); dtmf("D13579024680C", db, on, on, tw, 1); all++; good += ok("13579024680", db - 20); } CHECK(good == all, "DTMF level -40 to -8 dBFS, 45 and 100 ms, twist +-5 dB: %d of %d right", good, all);
    good = all = 0; for (float o = .985f; o < 1.016f; o += .01f) { start(); dtmf("D13579024680C", -20, 60, 60, 2, o); all++; good += ok("13579024680", -45); } CHECK(good == all, "DTMF frequency +-1.5 %%: %d of %d right", good, all);
    { int false_ = 0; static caller_id_t x; cid_init(&x); sp_t sp = {0}; for (int i = 0; i < 8000 * 600 / 40; i++) { int16_t b[40]; for (int j = 0; j < 40; j++) b[j] = sat16(speech(&sp, 5000) + 20 * rnd()); cid_feed(&x, b, 40); if (cid_get(&x, num) == CID_NUMBER) false_++; } CHECK(!false_, "10 minutes of speech on the wired phone: %d false numbers", false_); }
    { start(); for (int i = 0; i < 8000; i++) s[n++] = sat16(30000 * sinf(PI2f * 25 * i / 8000)); quiet(500); fsk(us); CHECK(ok(N1, -60), "number between the first and the second ring"); }
    END("caller number");
}
