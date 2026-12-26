/* call logic of the line together with the watch arbitration */
#include "t.h"
#include "phone_fsm.h"
#include "watches.h"

static phone_fsm_t F; static watches_t W;
static bool hook, aud; static ph_led_t led; static int pairs, clears, offs; static char dialled[64];
static ph_call_t seen[MAX_B7]; static int events[MAX_B7]; static char order[64];
static void o_hook(bool h) { hook = h; }
static void o_call(ph_call_t c) { ws_call(&W, c); }
static void o_audio(bool a) { aud = a; }
static void o_dial(const char *s) { strcat(dialled, s); }
static void o_pair(void) { pairs++; }
static void o_clear(void) { clears++; }
static void o_led(ph_led_t l) { led = l; }
static void o_off(void) { offs++; }
static const ph_ops_t ops = {o_hook, o_call, o_audio, o_dial, o_pair, o_clear, o_led, o_off};
static void show(int w, ph_call_t c) { seen[w] = c; events[w]++; char s[8]; sprintf(s, "%d%c ", w, "-IDAC"[c]); if (strlen(order) < 56) strcat(order, s); }

static void run(int ms, float hz, bool key) { static float acc; for (int t = 0; t < ms; t += 10) { acc += hz * 2 * 0.01f; int e = (int)acc; acc -= e; ph_tick(&F, e, key); } }
static void up(int w, bool on) { ws_connected(&W, w, on); if (!on) seen[w] = PH_CALL_NONE; ph_headset(&F, ws_ready(&W)); }
static void press(int ms) { run(ms, 0, 1); run(50, 0, 0); }
/* what bt.c does with the commands of a watch */
static bool answer(int w) { if (!ws_answer(&W, w)) return false; ph_answer(&F); return true; }
static void hangup(int w) { if (ws_hangup(&W, w)) ph_hangup(&F); }
static bool dial(int w, const char *n) { if (F.st != PH_IDLE || !ws_dial(&W, w)) return false; ph_headset(&F, true); return ph_dial(&F, n); }
static void fresh(int n)
{
    dialled[0] = order[0] = 0; pairs = clears = offs = 0; aud = hook = false; memset(seen, 0, sizeof seen); memset(events, 0, sizeof events);
    ws_init(&W, show); ph_init(&F, &ops); for (int i = 0; i < n; i++) up(i, true); run(500, 0, 0);
}
static int count(ph_call_t c) { int n = 0; for (int i = 0; i < MAX_B7; i++) n += seen[i] == c; return n; }
static void ring(void) { run(1000, 25, 0); }

int main(void)
{
    /* line logic, as in Rev H */
    fresh(1); ring(); CHECK(F.st == PH_RINGING && seen[0] == PH_CALL_INCOMING && !hook, "25 Hz ringing -> watch rings, line not taken");
    run(4000, 0, 0); CHECK(F.st == PH_RINGING, "still ringing during the 4 s pause");
    CHECK(answer(0) && hook && aud && seen[0] == PH_CALL_ACTIVE, "watch answers -> line taken, voice link opened");
    ph_audio(&F, true); run(60000, 0, 0); CHECK(F.st == PH_ACTIVE, "call stays up for 60 s");
    hangup(0); CHECK(!hook && !aud && seen[0] == PH_CALL_NONE, "watch hangs up -> line released"); run(1600, 0, 0); CHECK(F.st == PH_IDLE, "ready for the next call");
    fresh(1); ring(); run(7000, 0, 0); CHECK(F.st == PH_IDLE && seen[0] == PH_CALL_NONE, "caller gives up -> watch stops ringing");
    fresh(1); run(3000, 5, 0); CHECK(F.st == PH_IDLE, "pulse dialling on the wired phone does not ring the watch");
    fresh(1); run(1000, 20, 0); CHECK(F.st == PH_RINGING, "20 Hz ringing (USA) accepted"); fresh(1); run(1000, 50, 0); CHECK(F.st == PH_RINGING, "50 Hz ringing accepted");
    fresh(1); ring(); answer(0); ph_audio(&F, true); ph_line_tone(&F, true, false, 10); CHECK(!hook && seen[0] == PH_CALL_NONE, "busy tone -> hang up by itself");
    fresh(1); ring(); answer(0); ph_audio(&F, true); up(0, false); run(14000, 0, 0); CHECK(hook, "watch lost: line kept 14 s"); run(2000, 0, 0); CHECK(!hook, "watch lost for 15 s -> line released");
    fresh(1); ring(); answer(0); ph_audio(&F, true); up(0, false); run(5000, 0, 0); aud = false; up(0, true); CHECK(hook && aud && seen[0] == PH_CALL_ACTIVE, "watch returns in time -> call continues");
    fresh(0); ring(); CHECK(F.st == PH_RINGING && !hook, "ringing without a watch leaves the wired phone alone"); up(0, true); CHECK(seen[0] == PH_CALL_INCOMING, "watch connects while ringing -> it rings");
    fresh(0); ring(); press(100); CHECK(!hook, "button without a watch does not take the line");

    /* dialling */
    fresh(1); CHECK(dial(0, "10086") && hook && seen[0] == PH_CALL_DIALING, "dial from a watch -> line taken, watch shows dialling");
    run(4000, 0, 0); CHECK(!dialled[0], "digits wait for the voice link"); ph_audio(&F, true); run(2000, 0, 0); CHECK(!dialled[0], "no dial tone yet: wait"); run(600, 0, 0); CHECK(!strcmp(dialled, "10086"), "no dial tone recognised: dial after 2.5 s");
    CHECK(seen[0] == PH_CALL_DIALING, "digits sent, nobody answered: still dialling, not active"); ph_ringback(&F); CHECK(seen[0] == PH_CALL_ALERTING, "ring-back tone -> other phone rings (callsetup 3)");
    ph_answered(&F); CHECK(seen[0] == PH_CALL_ACTIVE, "called person answers -> call active"); ph_ringback(&F); CHECK(seen[0] == PH_CALL_ACTIVE, "      and it stays active");
    ph_dtmf(&F, '1'); CHECK(!strcmp(dialled, "100861"), "number key during the call"); hangup(0); CHECK(!hook, "hang up"); run(1600, 0, 0);
    fresh(1); dial(0, "123"); ph_audio(&F, true); run(100, 0, 0); ph_dialtone(&F); run(300, 0, 0); CHECK(!strcmp(dialled, "123"), "dial tone heard -> dial at once");
    fresh(1); dial(0, "123"); ph_audio(&F, true); ph_answered(&F); CHECK(seen[0] == PH_CALL_DIALING, "answer signal before the digits are sent is ignored"); hangup(0); CHECK(!hook && !dialled[0], "hang up before dialling");
    fresh(1); ring(); CHECK(!dial(0, "1"), "cannot dial while ringing"); fresh(1); CHECK(!dial(0, ""), "empty number refused");
    fresh(2); dial(1, "5"); up(1, false); run(100, 0, 0); up(1, true); CHECK(seen[1] == PH_CALL_DIALING && aud, "watch lost and back while dialling: still dialling");

    /* button */
    fresh(1); press(100); CHECK(hook && seen[0] == PH_CALL_ACTIVE, "button: move the wired-phone call to the watch"); ph_audio(&F, true); press(100); CHECK(!hook, "button again: hang up");
    fresh(0); run(3500, 0, 1); CHECK(!pairs && led == PH_LED_FAST, "hold 3 s: light blinks fast"); run(50, 0, 0); CHECK(pairs == 1 && !clears && led == PH_LED_FAST, "let go: search for a new watch, the others are kept");
    run(3500, 0, 1); CHECK(led == PH_LED_ON && !clears, "searching, hold 3 s again: light on"); run(50, 0, 0); CHECK(clears == 1 && pairs == 2, "let go: all watches forgotten, search again");
    ph_pairing(&F, false); CHECK(led == PH_LED_SLOW, "search finished without a watch: slow blinking");
    fresh(1); run(6500, 0, 1); CHECK(offs == 1 && led == PH_LED_OFF, "hold 6 s: switch off"); run(1000, 0, 1); run(50, 0, 0); CHECK(offs == 1 && !pairs && !clears && !hook, "      only once, nothing forgotten");
    fresh(1); ring(); answer(0); ph_audio(&F, true); press(3500); CHECK(hook && !pairs, "hold 3 s during a call: nothing"); run(6500, 0, 1); CHECK(!hook && offs == 1, "hold 6 s during a call: line released, switch off"); run(50, 0, 0);

    /* several watches */
    fresh(7); ring(); CHECK(count(PH_CALL_INCOMING) == 7, "7 watches: all 7 ring");
    order[0] = 0; CHECK(answer(4) && seen[4] == PH_CALL_ACTIVE && count(PH_CALL_NONE) == 6, "watch 4 answers: it has the call, the 6 others stop"); CHECK(!strcmp(order, "0- 1- 2- 3- 5- 6- 4C "), "the others are told first (%s)", order);
    CHECK(!answer(2) && seen[2] == PH_CALL_NONE && ws_is_owner(&W, 4) && !ws_is_owner(&W, 2), "watch 2 answers a moment later: too late, no voice link for it");
    ph_audio(&F, true); hangup(2); CHECK(hook && seen[4] == PH_CALL_ACTIVE, "hang-up from another watch is ignored"); up(2, false); CHECK(hook && aud, "another watch is lost: call goes on"); up(2, true); CHECK(seen[2] == PH_CALL_NONE, "      it comes back: does not see the call");
    CHECK(!dial(3, "9") && !dialled[0], "another watch cannot dial during the call"); hangup(4); CHECK(!hook && count(PH_CALL_NONE) == 7, "the watch with the call hangs up"); run(1600, 0, 0);
    ring(); CHECK(count(PH_CALL_INCOMING) == 7, "next call: all 7 ring again");
    fresh(7); ring(); hangup(1); CHECK(seen[1] == PH_CALL_NONE && count(PH_CALL_INCOMING) == 6 && !hook, "reject on watch 1: only watch 1 is silent"); run(4000, 0, 0); ring(); CHECK(seen[1] == PH_CALL_NONE, "      also on the next ring");
    up(1, false); up(1, true); CHECK(seen[1] == PH_CALL_NONE, "      also after a new connection"); CHECK(!answer(1), "      and it cannot answer this call any more"); CHECK(answer(6), "another watch answers");
    fresh(3); ring(); for (int i = 0; i < 3; i++) hangup(i); CHECK(count(PH_CALL_NONE) == MAX_B7 && !hook && F.st == PH_RINGING, "all reject: the wired phone still rings, line not touched"); run(7000, 0, 0); ring(); CHECK(count(PH_CALL_INCOMING) == 3, "      the next caller rings all again");
    fresh(4); ring(); answer(2); hangup(2); run(1600, 0, 0); press(100); CHECK(ws_is_owner(&W, 2), "button: the watch that was used last gets the call");
    fresh(4); ring(); press(100); CHECK(hook && count(PH_CALL_ACTIVE) == 1, "button while ringing: exactly one watch gets the call");
    fresh(7); dial(5, "77"); CHECK(seen[5] == PH_CALL_DIALING && count(PH_CALL_NONE) == 6, "one watch dials: the others see nothing"); ph_audio(&F, true); run(2600, 0, 0); ph_ringback(&F); ph_answered(&F); CHECK(seen[5] == PH_CALL_ACTIVE && count(PH_CALL_NONE) == 6 && events[0] == 0, "      until the end of the call set-up");
    /* random commands from 7 watches: rules that must always be true */
    fresh(7); seed = 11; int bad = 0, calls = 0, rounds = 200000; float hz = 0;
    for (int i = 0; i < rounds; i++)
    {
        int w = (int)((rnd() + 1) * 3.5f) % 7, a = (int)((rnd() + 1) * 500);
        bool h0 = hook;
        if (a < 8) answer(w); else if (a < 14) hangup(w); else if (a < 16) dial(w, "12"); else if (a < 22) up(w, !W.w[w].up); else if (a < 24) ph_audio(&F, aud && ws_ready(&W)); else if (a < 26) hz = hz > 0 ? 0 : 25; else if (a == 26) ph_line_tone(&F, true, false, 10); else if (a == 27) ph_ringback(&F); else if (a == 28) ph_answered(&F);
        run(10, hz, 0); calls += hook && !h0;
        int act = count(PH_CALL_DIALING) + count(PH_CALL_ALERTING) + count(PH_CALL_ACTIVE);
        if (act > 1 || (act && count(PH_CALL_INCOMING)) || (hook != (F.st == PH_ACTIVE)) || (act && !hook)) bad++;
        if (hook && W.owner < 0) bad++;
        for (int k = 0; k < 7; k++) if (W.w[k].up && seen[k] != W.w[k].view) bad++;
    }
    CHECK(!bad && calls > 100, "%d random steps with %d calls: never two watches in a call, line only taken with a watch (%d errors)", rounds, calls, bad);
    END("calls and watches");
}
