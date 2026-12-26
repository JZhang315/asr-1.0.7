#include "bridge.h"
#include "voice.h"
#include "line_dsp.h"
#include "watches.h"
#include "progress.h"
#include "battery.h"
#include <stdio.h>
#include <string.h>

#define RING_EVERY_MS   3000

static phone_fsm_t s_fsm;
static watches_t s_ws;
static progress_t s_pg;
static battery_t s_bat;
static bridge_ops_t O;
static bridge_saved_t s_saved;

static bool s_off;
static bool s_key = true;
static uint32_t s_ms, s_bat_ms, s_flash_ms;
static uint16_t s_mv;                   /* newest battery measurement */
static bool s_old_usb, s_off_begun;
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
    if (off_hook) voice_line(true);
    O.hook(off_hook);
    if (!off_hook) voice_line(false);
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
    ws_call(&s_ws, c);
}

static void op_audio(bool on) { O.voice(on ? s_ws.owner : -1, on); }

static void op_dial(const char *d)
{
    voice_dial(d);
    if (s_fsm.call == PH_CALL_DIALING && s_pg.st == PG_OFF) s_wait_dialled = true;
}

static void op_pair(void) { O.pair(); }
static void op_clear(void) { O.forget_all(); }
static void op_led(ph_led_t l) { s_led = l; }
static void op_off(void) { if (!s_bat.usb) s_off = true; }           /* with USB the board stays on */

static const ph_ops_t s_ops = {op_hook, op_call, op_audio, op_dial, op_pair, op_clear, op_led, op_off};

/* ------------------------------------------------------------ watches */

static const char *shown_number(void) { return s_number_known ? s_number : NULL; }

static void show(int w, ph_call_t c)
{
    O.show(w, c);
    if (c == PH_CALL_INCOMING) O.ring(w, shown_number());
}

static void ring_all(void)
{
    s_ring_ms = 0;
    for (int w = 0; w < MAX_B7; w++) if (s_ws.w[w].view == PH_CALL_INCOMING) O.ring(w, shown_number());
}

void bridge_connected(int w, bool up)
{
    if (w < 0 || w >= MAX_B7) return;
    ws_connected(&s_ws, w, up);
    ph_headset(&s_fsm, ws_ready(&s_ws));
}

void bridge_voice(bool up) { ph_audio(&s_fsm, up); }

void bridge_answer(int w)
{
    bool ok = s_fsm.st == PH_RINGING && ws_answer(&s_ws, w);
    O.reply(w, ok);
    if (ok) ph_answer(&s_fsm);
}

void bridge_hangup(int w) { if (ws_hangup(&s_ws, w)) ph_hangup(&s_fsm); }

static void dial(int w, const char *number)
{
    bool ok = number[0] && s_fsm.st == PH_IDLE && !s_off && ws_dial(&s_ws, w);
    O.reply(w, ok);
    if (!ok) return;
    if (number != s_number) strcpy(s_number, number);
    s_number_known = s_outgoing = true;
    ph_headset(&s_fsm, true);
    ph_dial(&s_fsm, s_number);
    if (strcmp(s_saved.last_number, s_number))
    {
        strcpy(s_saved.last_number, s_number);
        O.save(&s_saved);
    }
}

void bridge_dial(int w, const char *p)
{
    char n[32];
    int k = 0;
    if (*p == '>') { O.reply(w, false); return; }          /* memory dialling: this board has no phone book */
    for (; *p && *p != ';' && *p != '\r'; p++)
    {
        if (*p == '+' && !k) { n[k++] = '0'; n[k++] = '0'; }        /* international call */
        else if (((*p >= '0' && *p <= '9') || *p == '*' || *p == '#') && k < (int)sizeof(n) - 1) n[k++] = *p;
    }
    n[k] = 0;
    dial(w, n);
}

void bridge_redial(int w)
{
    char n[32];
    strcpy(n, s_saved.last_number);
    dial(w, n);
}

void bridge_key(int w, char k) { if (ws_is_owner(&s_ws, w)) ph_dtmf(&s_fsm, k); }

bool bridge_voice_allowed(int w) { return ws_is_owner(&s_ws, w) && s_fsm.st == PH_ACTIVE; }

bool bridge_current_call(int w, char *text, int size)
{
    static const int8_t status[] = {[PH_CALL_INCOMING] = 4, [PH_CALL_DIALING] = 2, [PH_CALL_ALERTING] = 3, [PH_CALL_ACTIVE] = 0};
    ph_call_t c = s_ws.w[w].view;
    int n;
    if (c == PH_CALL_NONE) return false;
    n = snprintf(text, size, "1,%d,%d,0,0", !s_outgoing, status[c]);
    if (s_number_known && s_number[0]) snprintf(text + n, size - n, ",\"%s\",%d", s_number, s_number[0] == '+' ? 145 : 129);
    return true;
}

void bridge_pairing_done(void) { ph_pairing(&s_fsm, false); }
bool bridge_busy(void) { return s_fsm.st != PH_IDLE; }
uint32_t bridge_last_used(int w) { return w >= 0 && w < MAX_B7 ? s_ws.w[w].used : 0; }
int bridge_battery_level(void) { return s_bat.usb ? 5 : bat_level(&s_bat); }

/* ------------------------------------------------------------ every 10 ms */

static void caller_step(void)
{
    char n[24];
    cid_kind_t k = voice_caller(n);
    if (s_cid_ms < 1000000) s_cid_ms += 10;
    if (k == CID_NONE || s_fsm.st == PH_ACTIVE) return;
    strcpy(s_number, k == CID_NUMBER ? n : "");
    s_number_known = true;
    s_cid_ms = 0;
    if (k == CID_NUMBER && strcmp(s_saved.last_number, n))  /* redial calls the newest number: dialled or caller */
    {
        strcpy(s_saved.last_number, n);
        O.save(&s_saved);
    }
    if (s_fsm.st == PH_RINGING) ring_all();                 /* the number came after the first ring: show it at once */
}

static void line_step(bool pol)
{
    bool tone;
    float db, far_db;
    int t = voice_tone();
    ph_line_tone(&s_fsm, t == LD_TONE_BUSY, t == LD_TONE_CONTINUOUS, 10);
    if (s_fsm.st != PH_ACTIVE) return;

    if (s_wait_dialled && !voice_dialling())
    {
        s_wait_dialled = false;
        s_pg.pol_known = s_saved.pol_known;
        pg_start(&s_pg, pol);
    }
    pg_tick(&s_pg, pol, 10);
    while (voice_level(&tone, &db, &far_db))
    {
        s_tone_blocks = tone ? s_tone_blocks + 1 : 0;
        if (s_tone_blocks == 10) ph_dialtone(&s_fsm);       /* 0.4 s of tone */
        pg_block(&s_pg, tone, db, far_db);
    }
    if (s_pg.st == PG_RINGBACK) ph_ringback(&s_fsm);
    if (s_pg.st == PG_ANSWERED)
    {
        ph_answered(&s_fsm);
        if (s_pg.pol_known != s_saved.pol_known)
        {
            s_saved.pol_known = s_pg.pol_known;
            O.save(&s_saved);
        }
        pg_stop(&s_pg);
    }
}

/* USB plugged in while the button is held for 1 s more: flash mode */
static void flash_key(bool key, bool usb)
{
    if (!key || !usb) s_flash_ms = 0;
    else if (s_flash_ms || !s_old_usb) s_flash_ms += 10;
    s_old_usb = usb;
    if (s_flash_ms >= 1000)
    {
        s_flash_ms = 0;
        op_hook(false);
        O.flash_mode();
    }
}

static void bat_empty(void) { s_off = true; }

static void off_step(bool key)
{
    if (!s_off_begun)
    {
        s_off_begun = true;
        ph_hangup(&s_fsm);
        op_hook(false);
        O.led(false);
    }
    if (key) return;                                        /* wait until the button is free */
    s_off_begun = s_off = false;
    O.off();
}

bool bridge_bt_start(void) { return !s_key && !s_off && bat_can_start(&s_bat); }

void bridge_bt_ready(bool any_saved)
{
    if (any_saved) return;                                  /* new board: search at once */
    ph_pairing(&s_fsm, true);
    O.pair();
}

void bridge_tick(const bridge_in_t *in)
{
    bool low_flash;
    s_ms += 10;
    s_key = in->key;
    s_bat.usb = in->usb;
    flash_key(in->key, in->usb);
    if (in->battery_mv) s_mv = in->battery_mv;
    if ((s_bat_ms += 10) >= 1000 || (!s_bat.mv && s_mv))
    {
        s_bat_ms = 0;
        bat_tick(&s_bat, s_mv, in->usb);
        s_mv = 0;
    }
    if (s_off) { off_step(in->key); return; }

    caller_step();
    ph_tick(&s_fsm, in->ring_edges, in->key);
    line_step(in->polarity);
    if (s_ws.call == PH_CALL_INCOMING && (s_ring_ms += 10) >= RING_EVERY_MS) ring_all();

    low_flash = s_bat.low && s_led == PH_LED_OFF && (s_ms % 4000 < 80 || (s_ms % 4000 >= 240 && s_ms % 4000 < 320));
    O.led(low_flash || s_led == PH_LED_ON || (s_led == PH_LED_SLOW && s_ms % 2000 < 100) || (s_led == PH_LED_FAST && s_ms % 250 < 125));
}

void bridge_init(const bridge_ops_t *ops, const bridge_saved_t *saved)
{
    O = *ops;
    memset(&s_saved, 0, sizeof(s_saved));
    if (saved) s_saved = *saved;
    s_saved.last_number[sizeof(s_saved.last_number) - 1] = 0;
    s_number[0] = 0;
    s_number_known = s_off = s_off_begun = false;
    s_key = s_old_usb = true;
    s_ms = s_bat_ms = s_flash_ms = s_mv = 0;
    pg_stop(&s_pg);
    voice_init();
    bat_init(&s_bat, bat_empty);
    ws_init(&s_ws, show);
    ph_init(&s_fsm, &s_ops);
}
