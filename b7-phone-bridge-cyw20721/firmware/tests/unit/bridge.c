/* The whole bridge: simulated Bluetooth side with MAX_B7 watches, simulated telephone line with real tones, FSK, DTMF and voice.
   Time is simulated, so minutes pass in moments. Needs MAX_B7 of 4 or more. */
#include "t.h"
#include "bridge.h"
#include "voice.h"
#define N MAX_B7
typedef struct { bool up; int call, setup, rings, ok, err, clips; char clip[32]; bool sco; long blocks; } bt_t;
static bt_t B[N]; static int rate = 16000, sco = -1, want = -1, t_sco, sco_fail, saves, pairs, forgets, offs, flashes, ms; static bool hook, led; static bridge_saved_t nv; static bridge_in_t in; static int blinks;
static float cad[4], voice_hz, mic_hz, ring_hz; static float tl; static int16_t play[60000]; static int pn, pi_; static char digits[64]; static float lastw[16000]; static int lw; static float todac; static int bad;
static void o_hook(bool h) { hook = h; }
static void o_led(bool l) { blinks += l && !led; led = l; }
static void o_off(void) { offs++; }
static void o_flash(void) { flashes++; }
static void o_save(const bridge_saved_t *s) { nv = *s; saves++; }
static void o_show(int w, ph_call_t c) { static const int st[] = {0, 1, 2, 3, 0}; if (!B[w].up) bad++; B[w].call = c == PH_CALL_ACTIVE; B[w].setup = st[c]; }
static void o_ring(int w, const char *n) { if (!B[w].up || B[w].setup != 1) bad++; B[w].rings++; if (n) { strcpy(B[w].clip, n); B[w].clips++; } }
static void o_reply(int w, bool ok) { if (ok) B[w].ok++; else B[w].err++; }
static void o_voice(int w, bool on) { want = on ? w : -1; t_sco = 80; }
static void o_pair(void) { pairs++; }
static void o_forget(void) { forgets++; }
static const bridge_ops_t ops = {o_hook, o_led, o_off, o_flash, o_save, o_show, o_ring, o_reply, o_voice, o_pair, o_forget};
static float gz(const float *s, int n, float f, float fs) { float k = 2 * cosf(PI2f * f / fs), a = 0, b = 0; for (int i = 0; i < n; i++) { float t = s[i] + k * a - b; b = a; a = t; } return (a * a + b * b - k * a * b) * 2 / n; }
static void listen(const float *s, int n, float fs)
{
    static const float hz[8] = {697, 770, 852, 941, 1209, 1336, 1477, 1633}; static int last = -1, same; float g[8], e = 1e-9f; int a = 0, b = 4, k = -1;
    for (int i = 0; i < n; i++) e += s[i] * s[i];
    for (int i = 0; i < 8; i++) g[i] = gz(s, n, hz[i], fs);
    for (int i = 1; i < 4; i++) if (g[i] > g[a]) a = i;
    for (int i = 5; i < 8; i++) if (g[i] > g[b]) b = i;
    if (e / n > 1e-3f && g[a] + g[b] > .8f * e && g[a] > .1f * e && g[b] > .1f * e) k = a * 4 + b - 4;
    if (k == last) same++; else { last = k; same = 1; }
    if (k >= 0 && same == 2 && strlen(digits) < 60) strncat(digits, &"123A456B789C*0#D"[k], 1);
}
static void step(void)
{
    static float ring_acc, buf[640]; static int nb, mt; int n = rate / 100;
    if (want != sco && (t_sco -= 10) <= 0)      /* the voice link needs 80 ms */
    {
        if (sco >= 0) { B[sco].sco = false; sco = -1; bridge_voice(false); }
        else if (sco_fail > 0) { sco_fail--; want = -1; }
        else if (B[want].up) { if (!bridge_voice_allowed(want)) bad++; sco = want; B[sco].sco = true; bridge_voice(true); }
        else want = -1;
    }
    if (hook)
    {
        int16_t x[160], y[160], o[160];
        if (sco >= 0)
        {
            for (int i = 0; i < n; i++, mt++) x[i] = mic_hz > 0 ? 8000 * sinf(PI2f * fmodf(mic_hz * (mt % rate) / rate, 1)) : 0;
            voice_to_line(x, n, rate); todac = 0;
            for (int i = 0; i < n; i++)
            {
                float v = 5 * gauss() + .2f * x[i]; bool on = cad[2] > 0 && fmodf(tl, cad[2] + cad[3]) < cad[2];
                if (on) v += 3200 * sinf(PI2f * fmodf(cad[0] * fmodf(tl / 1000, 1), 1)) + (cad[1] > 0 ? 3200 * sinf(PI2f * fmodf(cad[1] * fmodf(tl / 1000, 1), 1)) : 0);
                if (voice_hz > 0) v += 2600 * sinf(PI2f * fmodf(voice_hz * fmodf(tl / 1000, 1), 1)) * (.55f + .45f * sinf(PI2f * 4 * fmodf(tl / 1000, 1)));
                y[i] = sat16(v); tl += 1000.f / rate; if (tl > 60000 && cad[2] == 0) tl = 0;
                buf[nb++] = x[i] / 32768.f; todac += x[i] * (float)x[i];
            }
            if (nb >= rate / 50) { listen(buf, nb, rate); nb = 0; }
            voice_from_line(y, x, o, n, rate); for (int i = 0; i < n; i++) lastw[lw++ % 16000] = o[i] / 32768.f;
            B[sco].blocks++;
        }
        else tl += 10;
    }
    else
    {
        int16_t x[80]; for (int i = 0; i < 80; i++) x[i] = sat16(4 * gauss() + (pi_ < pn ? play[pi_++] : 0));
        voice_on_hook(x, 80);
        if (ring_hz > 0) { ring_acc += ring_hz * .02f; in.ring_edges = (int)ring_acc; ring_acc -= in.ring_edges; }
    }
    bridge_tick(&in); in.ring_edges = 0; ms += 10;
    int act = 0; for (int w = 0; w < N; w++) { if (B[w].up && (B[w].call || B[w].setup > 1)) act++; if (bridge_voice_allowed(w) && !hook) bad++; }
    if (act > 1) bad++;
}
static void run(int t) { for (; t > 0; t -= 10) step(); }
static bool until(bool (*f)(void), int t) { for (; t > 0; t -= 10) { if (f()) return true; step(); } return f(); }
static void up(int w, bool on)
{
    if (B[w].up == on) return;
    B[w].up = on; B[w].call = B[w].setup = 0;
    if (!on && (sco == w || want == w)) { if (sco == w) { B[w].sco = false; sco = -1; bridge_voice(false); } want = -1; }
    bridge_connected(w, on);
}
static void start(int n, const bridge_saved_t *s)
{
    memset(B, 0, sizeof B); memset(&in, 0, sizeof in); in.usb = true; in.battery_mv = 3900; sco = want = -1; sco_fail = saves = pairs = forgets = offs = flashes = bad = 0; ring_hz = voice_hz = mic_hz = 0; memset(cad, 0, sizeof cad);
    pn = pi_ = 0; digits[0] = 0; hook = false; bridge_init(&ops, s); for (int i = 0; i < n; i++) up(i, true); run(500);
}
static void tone(float a, float b, float on, float off) { cad[0] = a; cad[1] = b; cad[2] = on; cad[3] = off; tl = 0; }
static void ring(int t) { ring_hz = 25; run(t); ring_hz = 0; }
static void key(int t) { in.key = true; run(t); in.key = false; run(50); }
static double fph, ffr;
static void bit(int v) { for (ffr += 8000 / 1200.; ffr >= 1; ffr--) { fph += 6.283185307 * (v ? 1200 : 2200) / 8000; play[pn++] = 3000 * sin(fph); } }
static void fsk(const char *num)
{
    uint8_t m[64], x = 0; int k = 0; pn = 800; fph = ffr = 0; memset(play, 0, sizeof play); m[k++] = 0x80; m[k++] = 0; m[k++] = 1; m[k++] = 8; memcpy(m + k, "12251430", 8); k += 8; m[k++] = 2; m[k++] = strlen(num); memcpy(m + k, num, strlen(num)); k += strlen(num);
    m[1] = k - 2; for (int i = 0; i < k; i++) x += m[i];
    m[k++] = -x;
    for (int i = 0; i < 300; i++) bit(i & 1);
    for (int i = 0; i < 180; i++) bit(1);
    for (int i = 0; i < k; i++) { bit(0); for (int j = 0; j < 8; j++) bit(m[i] >> j & 1); bit(1); }
    bit(1); bit(1); pn += 400; pi_ = 0;
}
static void dtmf(const char *s) { static const float r[] = {697, 770, 852, 941}, c[] = {1209, 1336, 1477, 1633}; const char *keys = "123A456B789C*0#D"; pn = 0; for (; *s; s++) { int k = (int)(strchr(keys, *s) - keys); for (int i = 0; i < 1120; i++) play[pn++] = i < 560 ? 2500 * (sin(6.2831853 * r[k >> 2] * i / 8000) + sin(6.2831853 * c[k & 3] * i / 8000)) : 0; } for (int i = 0; i < 800; i++) play[pn++] = 0; pi_ = 0; }
static int n_setup(int s) { int n = 0; for (int i = 0; i < N; i++) n += B[i].setup == s && B[i].up; return n; }
static bool f_dialled(void) { return !strcmp(digits, "10086"); }
static bool f_alert(void) { return n_setup(3) == 1; }
static bool f_active(void) { for (int i = 0; i < N; i++) if (B[i].call) return true; return false; }
static bool f_down(void) { return !hook; }
static bool f_sco(void) { return sco >= 0; }
static bool f_clip(void) { return B[0].clip[0]; }
static char *clcc(int w) { static char t[64]; return bridge_current_call(w, t, sizeof t) ? t : "none"; }
static void after(void) { run(1700); }

static void calls(int r)
{
    rate = r;
    start(N, NULL); ring(620); { int n = 0; for (int i = 0; i < N; i++) n += B[i].rings == 1 && !B[i].clips; CHECK(n_setup(1) == N && n == N && !hook, "%d kHz: phone rings, all %d watches ring after 0.6 s at the latest, no number yet", r / 1000, N); }
    ring(400); run(300); fsk("13800138000"); until(f_clip, 3000); { int n = 0; for (int i = 0; i < N; i++) n += !strcmp(B[i].clip, "13800138000"); CHECK(n == N, "caller number (FSK after the first ring) goes to all %d at once", N); }
    CHECK(!strcmp(clcc(2), "1,1,4,0,0,\"13800138000\",129"), "call list of a ringing watch: %s", clcc(2)); bridge_hangup(1); int r1 = B[1].rings; run(2000); ring(1000); CHECK(!B[1].setup && B[1].rings == r1 && n_setup(1) == N - 1 && B[0].rings >= 3, "watch 1 rejects: only watch 1 is silent");
    bridge_answer(3); bridge_answer(2); CHECK(B[3].ok == 1 && B[3].call && !B[2].ok && B[2].err == 1 && hook && n_setup(1) == 0, "3 and 2 answer at the same moment: 3 gets the call, 2 gets ERROR, nobody rings any more"); until(f_sco, 1000); CHECK(sco == 3, "voice link to watch 3");
    CHECK(!bridge_voice_allowed(2) && bridge_voice_allowed(3), "voice link allowed only for watch 3"); CHECK(!strcmp(clcc(3), "1,1,0,0,0,\"13800138000\",129") && !strcmp(clcc(2), "none"), "call list: active on 3, none on 2");
    mic_hz = 1000; run(1500); CHECK(todac / (rate / 100) > 1e7f, "voice from the watch goes to the line"); mic_hz = 0; voice_hz = 600; lw = 0; run(1500); float a = gz(lastw, rate / 2, 600, rate), b = gz(lastw, rate / 2, 1700, rate); CHECK(a > 100 * b && a > 1, "voice from the line goes to the watch"); { int n = 0; for (int i = 0; i < N; i++) n += B[i].blocks > 0; CHECK(n == 1, "no voice for any other watch"); } voice_hz = 0;
    bridge_hangup(0); bridge_dial(2, "123;"); bridge_key(1, '5'); bridge_key(3, '9'); bridge_key(3, '1'); run(800); CHECK(hook && B[3].call && B[2].err == 2 && !strcmp(digits, "91"), "other watches cannot hang up, dial or send keys (keys on the line: \"%s\")", digits);
    bridge_hangup(3); run(200); CHECK(!hook && !B[3].call && sco < 0 && !strcmp(clcc(3), "none"), "watch 3 hangs up: line released, voice link closed"); after();
    ring(1000); CHECK(n_setup(1) == N && !strcmp(clcc(0), "1,1,4,0,0"), "next call: all ring, the old number is gone"); run(7000); CHECK(n_setup(1) == 0, "caller gives up");

    start(2, NULL); tone(450, 0, 1000, 0); bridge_dial(0, "10086;"); CHECK(B[0].ok == 1 && hook && B[0].setup == 2 && !B[1].setup, "watch 0 dials: line taken, callsetup 2, the other watch sees nothing"); run(1200); CHECK(digits[0] == '1', "dial tone recognised: digits are sent"); tone(0, 0, 0, 0); CHECK(until(f_dialled, 3000) && B[0].setup == 2, "digits on the line: %s", digits); CHECK(saves == 1 && !strcmp(nv.last_number, "10086"), "number saved for redial");
    run(1500); tone(450, 0, 1000, 4000); CHECK(until(f_alert, 3000) && !B[0].call, "ring-back tone: callsetup 3"); run(14000); CHECK(!B[0].call && hook, "14 s of ringing: not active"); CHECK(!strcmp(clcc(0), "1,0,3,0,0,\"10086\",129"), "call list: %s", clcc(0)); tone(0, 0, 0, 0); voice_hz = 500; ms = 0; CHECK(until(f_active, 5000) && !B[0].setup, "called person says hello: active after %d ms", ms); voice_hz = 0; run(3000);
    tone(450, 0, 350, 350); CHECK(until(f_down, 6000) && !B[0].call, "busy tone: line released"); tone(0, 0, 0, 0); after(); digits[0] = 0; bridge_redial(1); CHECK(B[1].ok == 1 && until(f_dialled, 8000), "redial from the other watch"); run(600); in.polarity = true; ms = 0; CHECK(until(f_active, 1000) && B[1].call && !B[0].call, "polarity change: active after %d ms", ms); CHECK(nv.pol_known && saves == 2, "the line's polarity signal is remembered");
    bridge_hangup(1); after(); in.polarity = false; { bridge_saved_t k = nv; start(1, &k); } digits[0] = 0; bridge_redial(0); until(f_dialled, 8000); run(600); voice_hz = 500; run(8000); CHECK(!B[0].call && B[0].setup, "after a restart: colour ring music is not an answer on this line"); in.polarity = true; CHECK(until(f_active, 1000), "      the polarity change is");
    CHECK(!bad, "no wrong command to any watch (%d)", bad);
}
static void rest(void)
{
    rate = 16000; start(3, NULL); dtmf("D13912345678C"); run(3000); CHECK(!B[0].rings, "DTMF caller number before the first ring: nothing shown"); ring(1000); CHECK(!strcmp(B[0].clip, "13912345678") && B[2].clips, "first ring already with the number"); run(7000); dtmf("D13912345678C"); run(12000); ring(1000); CHECK(B[1].setup == 1 && !strcmp(clcc(1), "1,1,4,0,0"), "number older than 8 s: not used"); run(7000);
    start(3, NULL); dtmf("D1C"); run(1000); ring(1000); CHECK(B[0].setup == 1 && B[0].clips && !B[0].clip[0], "hidden number: empty CLIP"); run(7000);
    start(1, NULL); bridge_dial(0, "+49301234;"); run(6000); CHECK(!strcmp(digits, "0049301234"), "international number: %s", digits); bridge_hangup(0); after(); bridge_dial(0, ">1;"); bridge_dial(0, ";"); CHECK(B[0].err == 2 && !hook, "memory dialling and empty number: ERROR"); { bridge_saved_t e = {0}; start(1, &e); bridge_redial(0); CHECK(B[0].err == 1 && !hook, "redial without a saved number: ERROR"); }
    start(2, NULL); sco_fail = 2; ring(1000); bridge_answer(0); run(9000); CHECK(sco == 0 && hook, "voice link fails twice: tried again, call kept"); up(0, false); run(5000); CHECK(hook && !bridge_voice_allowed(1), "watch lost in the call: line kept, no other watch gets the voice"); up(0, true); run(300); CHECK(B[0].call && sco == 0, "it comes back: call and voice are back"); up(0, false); run(16000); CHECK(!hook, "lost for 15 s: line released");
    start(0, NULL); bridge_bt_ready(false); CHECK(pairs == 1, "new board: searches by itself"); bridge_pairing_done(); blinks = 0; run(10000); CHECK(blinks == 5, "no watch: slow blinking (%d in 10 s)", blinks); start(2, NULL); bridge_bt_ready(true); CHECK(!pairs, "saved watches: no search"); key(3200); CHECK(pairs == 1 && !forgets, "button 3 s: search for one more watch"); key(3200); CHECK(pairs == 2 && forgets == 1, "button 3 s while searching: forget all, search again"); bridge_pairing_done();
    key(6500); CHECK(!offs, "button 6 s with USB: stays on"); in.usb = false; in.key = true; run(6500); CHECK(!offs && !led, "button 6 s without USB: light off, waits for the button"); in.key = false; run(20); CHECK(offs == 1, "      off when the button is free");
    start(1, NULL); in.usb = false; run(100); in.key = true; run(100); in.usb = true; run(1200); CHECK(flashes == 1, "USB plugged in with the button held: flash mode"); in.key = false; run(100);
    start(1, NULL); in.usb = false; in.battery_mv = 3450; run(20000); blinks = 0; run(8000); CHECK(!offs && blinks == 4, "battery low: two short flashes every 4 s"); ring(1000); bridge_answer(0); run(500); in.battery_mv = 3100; run(30000); CHECK(offs >= 1 && !hook, "battery empty during a call: line released, board off"); start(0, NULL); in.usb = false; in.battery_mv = 3350; run(20000); CHECK(!bridge_bt_start(), "battery too empty to start"); in.battery_mv = 3700; run(10000); CHECK(bridge_bt_start(), "charged: Bluetooth may start");
    CHECK(!bad, "no wrong command to any watch (%d)", bad);
    start(N, NULL); seed = 77; int calls_ = 0, answered[N] = {0};
    for (int i = 0; i < 60000; i++)
    {
        int w = (int)((rnd() + 1) * N / 2) % N, a = (int)((rnd() + 1) * 500); bool h = hook;
        if (a < 5) { bridge_answer(w); if (hook && !h) answered[w]++; } else if (a < 8) bridge_hangup(w); else if (a < 9) bridge_dial(w, "12;"); else if (a < 12) up(w, !B[w].up); else if (a < 14) ring_hz = ring_hz > 0 ? 0 : 25; else if (a == 14) bridge_key(w, '1'); else if (a == 15) bridge_redial(w); else if (a == 16) tone(450, 0, 350, 350); else if (a < 20) tone(0, 0, 0, 0); else if (a == 20) in.polarity = !in.polarity;
        calls_ += hook && !h; step(); for (int k = 0; k < N; k++) if (B[k].sco && want == k && !(B[k].call || B[k].setup > 1)) bad++;
    }
    { int n = 0; for (int i = 0; i < N; i++) n += answered[i] > 0; CHECK(!bad && calls_ > 30 && n == N, "10 minutes of random commands, %d calls, every watch answered some: no rule broken (%d)", calls_, bad); }
}
int main(int argc, char **argv) { int p = argc > 1 ? atoi(argv[1]) : 0; if (p == 0) calls(16000); else if (p == 1) calls(8000); else rest(); END("whole bridge"); }
