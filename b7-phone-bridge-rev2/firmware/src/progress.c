#include "progress.h"
#include "b7_config.h"
#include <string.h>
#include <math.h>

#define BLK             40      /* ms */
#define RB_ON_LONG      18      /* 0.7 s of tone: longer than any busy tone */
#define RB_ON_SHORT     7
#define RB_OFF_LONG     25      /* short tones (UK) must be followed by 1 s of silence */
#define RB_ON_MAX       90      /* longer: this is a dial tone */
#define OFF_FIRST       160     /* 6.4 s: longest pause of any country, used until the pause of this line is known */
#define VOICE_MIN_DB    (-50.0f)
#define SETTLE_MS       250

static void done(progress_t *p, pg_reason_t why)
{
    p->st = PG_ANSWERED;
    p->why = why;
}

void pg_start(progress_t *p, bool pol)
{
    bool known = p->pol_known;
    memset(p, 0, sizeof(*p));
    p->pol_known = known;
    p->pol0 = pol;
    p->floor = -20.0f;                  /* falls to the real noise with the first quiet block */
    p->st = PG_WAIT;
}

void pg_stop(progress_t *p) { p->st = PG_OFF; }

void pg_tick(progress_t *p, bool pol, int ms)
{
    if (p->st != PG_WAIT && p->st != PG_RINGBACK) return;
    p->ms += ms;
    p->pol_ms = pol != p->pol0 ? p->pol_ms + ms : 0;
    if (p->pol_ms >= 100)
    {
        p->pol_known = true;
        done(p, PG_BY_POLARITY);
    }
    else if (p->st == PG_WAIT && !p->on && p->ms >= ANSWER_UNKNOWN_S * 1000) done(p, PG_BY_TIME);
}

void pg_block(progress_t *p, bool tone, float db, float far_db)
{
    bool voice;
    if ((p->st != PG_WAIT && p->st != PG_RINGBACK) || p->ms < SETTLE_MS) return;

    if (tone)
    {
        if (p->off && p->bursts && p->off >= RB_ON_SHORT && p->off > p->max_off) p->max_off = p->off;
        p->off = 0;
        p->on++;
        p->last_on = p->on;
        if (p->on == RB_ON_LONG)
        {
            p->st = PG_RINGBACK;
            p->bursts++;
            p->voice = 0;
        }
        if (p->on == RB_ON_MAX)         /* dial tone or a fault tone, not ring-back */
        {
            p->st = PG_WAIT;
            p->bursts = p->max_off = 0;
        }
        return;
    }
    p->off++;
    p->on = 0;
    if (p->off == RB_OFF_LONG && p->last_on >= RB_ON_SHORT && p->last_on < RB_ON_LONG)
    {
        p->st = PG_RINGBACK;
        p->bursts++;
        p->last_on = 0;
    }

    /* Voice of the other person. While the user of the watch talks, the rest of the echo could look like a voice. */
    if (far_db > -45.0f) p->far_hang = 6;
    else if (p->far_hang) p->far_hang--;
    if (db < p->floor) p->floor = db;
    else p->floor += 0.02f;
    if (p->floor < -80.0f) p->floor = -80.0f;
    /* a voice changes its level all the time; hiss, hum and exchange noise do not */
    p->moving = p->off > 2 && fabsf(db - p->last_db) > 1.5f ? 2 : p->moving ? p->moving - 1 : 0;
    p->last_db = db;
    voice = !p->far_hang && p->moving && db > VOICE_MIN_DB && db > p->floor + 10.0f;
    p->voice += voice ? 1.0f : -0.25f;
    if (p->voice < 0) p->voice = 0;

    if (p->pol_known || !ANSWER_BY_VOICE)
    {
        if (p->voice >= 15000 / BLK)    /* a long talk without the signal: this line does not have it any more */
        {
            p->pol_known = false;
            done(p, PG_BY_VOICE);
        }
        return;
    }
    if (p->st == PG_RINGBACK)
    {
        int limit = p->max_off ? p->max_off + p->max_off / 8 + 25 : OFF_FIRST;
        if (limit > OFF_FIRST) limit = OFF_FIRST;
        if (p->voice >= 8) done(p, PG_BY_VOICE);
        else if (p->off >= limit) done(p, PG_BY_TONE_END);
    }
    else if (p->voice >= 40) done(p, PG_BY_VOICE);
}
