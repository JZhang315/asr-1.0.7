/* Joins everything: telephone line (phone_fsm), watches, Bluetooth, voice path, caller number, answer detection, battery */
#include "app.h"
#include "board.h"
#include "bt.h"
#include "audio.h"
#include "line_dsp.h"
#include "phone_fsm.h"
#include "watches.h"
#include "progress.h"
#include "battery.h"
#include "b7_config.h"
#include "btstack.h"
#include <stdio.h>
#include <string.h>

#define RING_EVERY_MS   3000
#define BT_START_MAX_MS 20000

static phone_fsm_t s_fsm;
static watches_t s_ws;
static progress_t s_pg;
static battery_t s_bat;
static btstack_timer_source_t s_timer;

static bool s_started, s_first, s_off;
static uint32_t s_ms, s_start_ms;
static ph_led_t s_led;

static char s_number[32];               /* the other side of the present call */
static bool s_number_known, s_outgoing;
static uint32_t s_cid_ms;               /* age of a number that came before the first ring */
static uint32_t s_ring_ms;
static bool s_wait_dialled;             /* digits are being sent: answer detection starts after them */
static int s_tone_blocks;

/* ------------------------------------------------------------ what the call logic can do */

static void op_hook(bool off_hook)
{
    if (!off_hook) pg_stop(&s_pg);
    s_wait_dialled = false;
    s_tone_blocks = 0;
    board_hook(off_hook);
    audio_line(off_hook);
}

static void op_call(ph_call_t c)
{
    if (c == PH_CALL_INCOMING)
    {
        s_outgoing = false;
        s_ring_ms = 0;
        if (s_ws.call != PH_CALL_INCOMING && s_number_known && s_cid_ms > CID_KEEP_MS) s_number_known = false;
    }
    if (c == PH_CALL_NONE)
    {
        s_number_known = false;
        s_number[0] = 0;
    }
    printf("call: %s\n", (const char *[]){"none", "incoming", "dialling", "other phone rings", "active"}[c]);
    ws_call(&s_ws, c);
}

static void op_audio(bool on) { bt_audio(s_ws.owner, on && s_ws.owner >= 0); }

static void op_dial(const char *d)
{
    audio_dial(d);
    if (s_fsm.call == PH_CALL_DIALING && s_pg.st == PG_OFF) s_wait_dialled = true;
}

static void op_pair(void) { bt_pair(); }
static void op_clear(void) { bt_clear(); }
static void op_led(ph_led_t l) { s_led = l; }
static void op_off(void) { if (!board_usb()) s_off = true; }           /* with USB the board stays on */

static const ph_ops_t s_ops = {op_hook, op_call, op_audio, op_dial, op_pair, op_clear, op_led, op_off};

/* ------------------------------------------------------------ watches */

static const char *shown_number(void) { return s_number_known ? s_number : NULL; }

static void show(int w, ph_call_t c)
{
    bt_show(w, c);
    if (c == PH_CALL_INCOMING) bt_ring(w, shown_number());
}

static void ring_all(void)
{
    s_ring_ms = 0;
    for (int w = 0; w < MAX_B7; w++) if (s_ws.w[w].view == PH_CALL_INCOMING) bt_ring(w, shown_number());
}

static void ev_connected(int w, bool up, bool ready)
{
    (void)ready;
    ws_connected(&s_ws, w, up);
    ph_headset(&s_fsm, ws_ready(&s_ws));
}

static void ev_audio(bool up) { ph_audio(&s_fsm, up); }

static void ev_answer(int w)
{
    bool ok = s_fsm.st == PH_RINGING && ws_answer(&s_ws, w);
    bt_reply(w, ok);
    if (ok)
    {
        ph_answer(&s_fsm);
        bt_save();                      /* order of use */
    }
}

static void ev_hangup(int w) { if (ws_hangup(&s_ws, w)) ph_hangup(&s_fsm); }

static void dial(int w, const char *number)
{
    bool ok = number[0] && s_fsm.st == PH_IDLE && !s_off && ws_dial(&s_ws, w);
    bt_reply(w, ok);
    if (!ok) return;
    if (number != s_number) strcpy(s_number, number);
    s_number_known = s_outgoing = true;
    ph_headset(&s_fsm, true);
    ph_dial(&s_fsm, s_number);
    strcpy(bt_settings.last_number, s_number);
    bt_save();
}

static void ev_dial(int w, const char *p)
{
    char n[32];
    int k = 0;
    if (*p == '>') { bt_reply(w, false); return; }          /* memory dialling: this board has no phone book */
    for (; *p && *p != ';' && *p != '\r'; p++)
    {
        if (*p == '+' && !k) { n[k++] = '0'; n[k++] = '0'; }        /* international call */
        else if (((*p >= '0' && *p <= '9') || *p == '*' || *p == '#') && k < (int)sizeof(n) - 1) n[k++] = *p;
    }
    n[k] = 0;
    dial(w, n);
}

static void ev_redial(int w) { dial(w, bt_settings.last_number); }

static void ev_key(int w, char k) { if (ws_is_owner(&s_ws, w)) ph_dtmf(&s_fsm, k); }

static bool ev_audio_allowed(int w) { return ws_is_owner(&s_ws, w) && s_fsm.st == PH_ACTIVE; }

static bool ev_current_call(int w, char *text, int size)
{
    static const int8_t status[] = {[PH_CALL_INCOMING] = 4, [PH_CALL_DIALING] = 2, [PH_CALL_ALERTING] = 3, [PH_CALL_ACTIVE] = 0};
    ph_call_t c = s_ws.w[w].view;
    int n;
    if (c == PH_CALL_NONE) return false;
    n = snprintf(text, size, "1,%d,%d,0,0", !s_outgoing, status[c]);
    if (s_number_known && s_number[0]) snprintf(text + n, size - n, ",\"%s\",%d", s_number, s_number[0] == '+' ? 145 : 129);
    return true;
}

static void ev_pairing_done(bool ok) { (void)ok; ph_pairing(&s_fsm, false); }
static uint32_t ev_last_used(int w) { return s_ws.w[w].used; }

static const bt_events_t s_events = {ev_connected, ev_audio, ev_answer, ev_hangup, ev_dial, ev_redial, ev_key, ev_audio_allowed, ev_current_call, ev_pairing_done, ev_last_used};

/* ------------------------------------------------------------ every 10 ms */

static void caller_step(void)
{
    char n[24];
    cid_kind_t k = audio_caller(n);
    if (s_cid_ms < 1000000) s_cid_ms += 10;
    if (k == CID_NONE || s_fsm.st == PH_ACTIVE) return;
    printf("caller number: %s\n", k == CID_NUMBER ? n : "hidden");
    strcpy(s_number, k == CID_NUMBER ? n : "");
    s_number_known = true;
    s_cid_ms = 0;
    if (s_fsm.st == PH_RINGING) ring_all();                 /* the number came after the first ring: show it at once */
}

static void line_step(void)
{
    bool tone, pol;
    float db, far_db;
    int t = audio_tone();
    ph_line_tone(&s_fsm, t == LD_TONE_BUSY, t == LD_TONE_CONTINUOUS, 10);
    if (s_fsm.st != PH_ACTIVE) return;

    pol = board_polarity();
    if (s_wait_dialled && !audio_dialling())
    {
        s_wait_dialled = false;
        s_pg.pol_known = bt_settings.pol_known;
        pg_start(&s_pg, pol);
    }
    pg_tick(&s_pg, pol, 10);
    while (audio_level(&tone, &db, &far_db))
    {
        s_tone_blocks = tone ? s_tone_blocks + 1 : 0;
        if (s_tone_blocks == 10) ph_dialtone(&s_fsm);       /* 0.4 s of tone */
        pg_block(&s_pg, tone, db, far_db);
    }
    if (s_pg.st == PG_RINGBACK) ph_ringback(&s_fsm);
    if (s_pg.st == PG_ANSWERED)
    {
        printf("answered: %s\n", (const char *[]){"", "polarity", "voice", "ring-back tone stopped", "time limit"}[s_pg.why]);
        ph_answered(&s_fsm);
        if (s_pg.pol_known != bt_settings.pol_known)
        {
            bt_settings.pol_known = s_pg.pol_known;
            bt_save();
        }
        pg_stop(&s_pg);
    }
}

/* USB plugged in while the button is held for 1 s more: flash mode (the ROM starts it because the button is held during reset) */
static void flash_key(bool key, bool usb)
{
    static bool old_usb = true;
    static uint32_t t;
    if (!key || !usb) t = 0;
    else if (t || !old_usb) t += 10;
    old_usb = usb;
    if (t >= 1000)
    {
        board_hook(false);
        board_reset();
    }
}

static void bat_empty(void) { s_off = true; }

static void off_step(bool key)
{
    static uint32_t t;
    if (!t)
    {
        ph_hangup(&s_fsm);
        op_hook(false);
        if (s_started) bt_power(false);                     /* say goodbye to the watches */
    }
    board_led(false);
    t += 10;
    if (t >= 1500 && !key) board_off();                     /* the button must be free: it also selects the flash mode */
}

static void tick(btstack_timer_source_t *ts)
{
    bool key = board_key(), usb = board_usb(), low_flash;
    btstack_run_loop_set_timer(ts, 10);
    btstack_run_loop_add_timer(ts);
    s_ms += 10;
    board_alive();
    flash_key(key, usb);
    if (s_ms % 1000 == 0 || !s_bat.mv)
    {
        int old = bat_level(&s_bat);
        bat_tick(&s_bat, board_battery_mv(), usb);
        if (s_started && bt_working() && bat_level(&s_bat) != old) bt_battery(bat_level(&s_bat));
    }
    if (s_off) { off_step(key); return; }

    if (!s_started)
    {
        /* wait until the button is free and the battery has enough energy; one short flash per second */
        board_led(s_ms % 1000 < 50);
        if (key || !bat_can_start(&s_bat)) return;
        s_started = true;
        bt_power(true);
    }
    if (!bt_working())
    {
        if ((s_start_ms += 10) > BT_START_MAX_MS) board_reset();            /* Bluetooth chip does not answer */
    }
    else if (!s_first)
    {
        s_first = true;
        s_start_ms = 0;
        bt_battery(bat_level(&s_bat));
        if (!bt_saved())                                    /* new board: search at once */
        {
            ph_pairing(&s_fsm, true);
            bt_pair();
        }
    }

    caller_step();
    ph_tick(&s_fsm, board_ring_edges(), key);
    line_step();
    if (s_ws.call == PH_CALL_INCOMING && (s_ring_ms += 10) >= RING_EVERY_MS) ring_all();
    bt_tick(s_fsm.st != PH_IDLE);
    board_audio_trim(audio_trim_ppm());

    low_flash = s_bat.low && s_led == PH_LED_OFF && (s_ms % 4000 < 80 || (s_ms % 4000 >= 240 && s_ms % 4000 < 320));
    board_led(low_flash || s_led == PH_LED_ON || (s_led == PH_LED_SLOW && s_ms % 2000 < 100) || (s_led == PH_LED_FAST && s_ms % 250 < 125));
}

void app_init(void)
{
    audio_init();
    bat_init(&s_bat, bat_empty);
    ws_init(&s_ws, show);
    ph_init(&s_fsm, &s_ops);
    bt_init(&s_events);
    btstack_run_loop_set_timer_handler(&s_timer, tick);
    btstack_run_loop_set_timer(&s_timer, 10);
    btstack_run_loop_add_timer(&s_timer);
}
