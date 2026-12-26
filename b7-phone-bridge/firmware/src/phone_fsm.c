#include "phone_fsm.h"
#include <string.h>

#define TICK            10
#define RING_WIN_MS     200     /* AC optocoupler gives 2 pulses per ring cycle: 15-70 Hz -> 6-28 per window */
#define RING_MIN        6
#define RING_MAX        30
#define RING_GAP_MS     6500    /* longest silence between rings (4-5 s in most countries) */
#define RELEASE_MS      1500    /* keep the line on-hook long enough to clear the call */
#define NO_AUDIO_MS     15000   /* off-hook but the headset is gone */
#define AUDIO_RETRY_MS  3000
#define DIAL_WAIT_MS    1200    /* wait for dial tone */
#define KEY_MS          30
#define KEY_LONG_MS     3000    /* let go after this: pair (only without a call) */
#define KEY_SECOND_MS   400     /* two short presses: call the newest number */
#define KEY_OFF_MS      6000    /* still held: switch off */
#define CID_MISS_MAX    3       /* so many calls without a number: do not wait for it any more */
#define CONT_TONE_MS    20000   /* dial tone for this long: nobody is there */

static void led(phone_fsm_t *f)
{
    ph_led_t l = f->key_off ? PH_LED_OFF : f->pairing || (f->key_long && f->st == PH_IDLE) ? PH_LED_FAST : f->st == PH_RINGING ? PH_LED_FAST
               : f->st == PH_ACTIVE ? PH_LED_ON : f->bt ? PH_LED_OFF : PH_LED_SLOW;
    if (l != f->led) f->op->led(f->led = l);
}

static void go(phone_fsm_t *f, ph_state_t s)
{
    f->st = s;
    f->t_state = f->t_quiet = f->t_noaudio = f->t_tone = 0;
    f->t_audio_retry = 0;
    f->good = 0;
    led(f);
}

static void off_hook(phone_fsm_t *f, ph_call_t c)
{
    f->op->hook(true);
    go(f, PH_ACTIVE);
    f->op->call(c);
    if (!f->audio) f->op->audio(true);
}

static void release(phone_fsm_t *f)
{
    f->op->hook(false);
    f->number[0] = 0;
    f->dial_delay = 0;
    go(f, PH_RELEASE);
    f->op->call(PH_CALL_NONE);
    f->op->audio(false);
}

static void tell(phone_fsm_t *f)
{
    f->told = true;
    f->op->call(PH_CALL_INCOMING);
}

void ph_caller(phone_fsm_t *f, bool known)
{
    f->caller = known;
    if (known) f->cid_miss = 0;
}

void ph_init(phone_fsm_t *f, const ph_ops_t *op)
{
    memset(f, 0, sizeof(*f));
    f->op = op;
    op->hook(false);
    f->led = PH_LED_SLOW;
    op->led(PH_LED_SLOW);
}

void ph_answer(phone_fsm_t *f)
{
    if (f->st == PH_RINGING) off_hook(f, PH_CALL_ACTIVE);
}

void ph_hangup(phone_fsm_t *f)
{
    if (f->st == PH_ACTIVE) release(f);
    else if (f->st == PH_RINGING)
    {
        /* reject: a phone line has no reject signal, so answer and hang up would cost the caller. Just stop ringing the headset. */
        f->op->call(PH_CALL_NONE);
        f->t_quiet = 0;
        go(f, PH_RELEASE);
        f->t_state = 0;
        f->number[0] = 1;       /* mark: wait until ringing has really ended */
    }
}

bool ph_dial(phone_fsm_t *f, const char *number)
{
    if (f->st != PH_IDLE || !f->bt || !number || !number[0]) return false;
    strncpy(f->number, number, sizeof(f->number) - 1);
    f->number[sizeof(f->number) - 1] = 0;
    f->dial_delay = DIAL_WAIT_MS;
    off_hook(f, PH_CALL_DIALING);
    return true;
}

void ph_dtmf(phone_fsm_t *f, char key)
{
    char s[2] = {key, 0};
    if (f->st == PH_ACTIVE && !f->dial_delay) f->op->dial(s);
}

void ph_headset(phone_fsm_t *f, bool connected)
{
    f->bt = connected;
    if (connected)
    {
        f->pairing = false;
        if (f->st == PH_RINGING && f->told) f->op->call(PH_CALL_INCOMING);
        if (f->st == PH_ACTIVE)
        {
            f->op->call(PH_CALL_ACTIVE);
            f->op->audio(true);
        }
    }
    else f->audio = false;
    led(f);
}

void ph_audio(phone_fsm_t *f, bool up)
{
    f->audio = up;
    f->t_noaudio = f->t_audio_retry = 0;
}

void ph_pairing(phone_fsm_t *f, bool on)
{
    f->pairing = on;
    led(f);
}

void ph_line_tone(phone_fsm_t *f, bool busy, bool continuous, uint32_t ms)
{
    if (f->st != PH_ACTIVE) return;
    if (busy)
    {
        release(f);
        return;
    }
    f->t_tone = continuous ? f->t_tone + ms : 0;
    if (f->t_tone >= CONT_TONE_MS) release(f);
}

static void key_short(phone_fsm_t *f)
{
    switch (f->st)
    {
    case PH_RINGING: ph_answer(f); break;
    case PH_ACTIVE:  release(f); break;
    case PH_IDLE:
        if (!f->bt) break;
        if (f->t_second)
        {
            f->t_second = 0;
            f->op->redial();
        }
        else f->t_second = KEY_SECOND_MS;       /* one press or two? */
        break;
    default: break;
    }
}

void ph_tick(phone_fsm_t *f, uint16_t ring_edges, bool key_down)
{
    f->t_state += TICK;

    /* button */
    if (key_down)
    {
        f->t_key += TICK;
        if (f->t_key >= KEY_MS) f->key = true;
        if (f->t_key >= KEY_LONG_MS && !f->key_long)
        {
            f->key_long = true;
            led(f);
        }
        if (f->t_key >= KEY_OFF_MS && !f->key_off)
        {
            f->key_off = true;
            if (f->st == PH_ACTIVE) release(f);
            led(f);
            f->op->off();
        }
    }
    else
    {
        bool shortp = f->key && !f->key_long, pair = f->key_long && !f->key_off && f->st == PH_IDLE, any = f->key_long;
        f->key = f->key_long = f->key_off = false;
        f->t_key = 0;
        if (shortp) key_short(f);
        if (pair)
        {
            f->pairing = true;
            f->op->pair();
        }
        if (any) led(f);
    }

    if (f->t_second && (f->st != PH_IDLE || !f->bt || f->good || f->edges + ring_edges > 1)) f->t_second = 0;   /* the line rings: forget the press */
    if (f->t_second && !key_down)
    {
        f->t_second = f->t_second > TICK ? f->t_second - TICK : 0;
        if (!f->t_second) off_hook(f, PH_CALL_ACTIVE);  /* only one press: move the call of the wired phone to the headset */
    }

    /* ring frequency check */
    bool ring_now = false;
    f->edges += ring_edges;
    f->t_edge_win += TICK;
    if (f->t_edge_win >= RING_WIN_MS)
    {
        ring_now = f->edges >= RING_MIN && f->edges <= RING_MAX;
        f->good = ring_now ? (f->good < 255 ? f->good + 1 : 255) : 0;
        f->edges = 0;
        f->t_edge_win = 0;
    }

    switch (f->st)
    {
    case PH_IDLE:
        if (f->good >= 2)
        {
            go(f, PH_RINGING);
            f->told = false;
            if (f->caller || !f->cid_wait || f->cid_miss >= CID_MISS_MAX) tell(f);
        }
        break;

    case PH_RINGING:
        /* the number comes between the first and the second ring: wait for it, but not longer than the second ring */
        if (!f->told && (f->caller || f->t_state >= f->cid_wait || (ring_now && f->t_quiet >= 1200)))
        {
            if (!f->caller) f->cid_miss++;
            tell(f);
        }
        f->t_quiet = ring_now ? 0 : f->t_quiet + TICK;
        if (f->t_quiet >= RING_GAP_MS)      /* caller gave up, or the wired phone answered */
        {
            f->op->call(PH_CALL_NONE);
            go(f, PH_IDLE);
        }
        break;

    case PH_ACTIVE:
        if (f->dial_delay && f->audio)
        {
            f->dial_delay = f->dial_delay > TICK ? f->dial_delay - TICK : 0;
            if (!f->dial_delay)
            {
                f->op->dial(f->number);
                f->number[0] = 0;
                f->op->call(PH_CALL_ACTIVE);
            }
        }
        if (!f->audio)
        {
            f->t_noaudio += TICK;
            f->t_audio_retry += TICK;
            if (f->t_noaudio >= NO_AUDIO_MS) release(f);
            else if (f->bt && f->t_audio_retry >= AUDIO_RETRY_MS)
            {
                f->t_audio_retry = 0;
                f->op->audio(true);
            }
        }
        break;

    case PH_RELEASE:
        if (f->number[0] == 1)              /* rejected: stay quiet until the caller stops */
        {
            f->t_quiet = ring_now ? 0 : f->t_quiet + TICK;
            if (f->t_quiet >= RING_GAP_MS)
            {
                f->number[0] = 0;
                go(f, PH_IDLE);
            }
        }
        else if (f->t_state >= RELEASE_MS) go(f, PH_IDLE);
        break;
    }
}
