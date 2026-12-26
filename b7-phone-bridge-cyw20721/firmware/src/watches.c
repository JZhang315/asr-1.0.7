#include "watches.h"
#include <string.h>

static void show(watches_t *s, int w, ph_call_t c)
{
    if (!s->w[w].up) c = PH_CALL_NONE;
    if (s->w[w].view == c) return;
    s->w[w].view = c;
    if (s->w[w].up) s->show(w, c);
}

static void update(watches_t *s)
{
    /* first silence the losers, then tell the winner */
    for (int pass = 0; pass < 2; pass++)
        for (int w = 0; w < MAX_B7; w++)
        {
            ph_call_t c;
            if (s->call == PH_CALL_INCOMING) c = s->w[w].rejected ? PH_CALL_NONE : PH_CALL_INCOMING;
            else c = w == s->owner ? s->call : PH_CALL_NONE;
            if ((c != PH_CALL_NONE) == (pass == 1)) show(s, w, c);
        }
}

static int last_used(const watches_t *s)
{
    int best = -1;
    for (int w = 0; w < MAX_B7; w++)
        if (s->w[w].up && (best < 0 || s->w[w].used > s->w[best].used)) best = w;
    return best;
}

static void take(watches_t *s, int w)
{
    s->owner = w;
    if (w >= 0) s->w[w].used = ++s->stamp;
}

void ws_init(watches_t *s, void (*show_)(int w, ph_call_t c))
{
    memset(s, 0, sizeof(*s));
    s->show = show_;
    s->owner = -1;
}

void ws_connected(watches_t *s, int w, bool up)
{
    if (s->w[w].up == up) return;
    s->w[w].up = up;
    s->w[w].view = PH_CALL_NONE;            /* a new connection starts with "no call" on both sides */
    update(s);
}

void ws_call(watches_t *s, ph_call_t c)
{
    if (c == PH_CALL_INCOMING && s->call != PH_CALL_INCOMING)
        for (int w = 0; w < MAX_B7; w++) s->w[w].rejected = false;
    if (c >= PH_CALL_DIALING && s->owner < 0) take(s, last_used(s));   /* the button on the board was used */
    s->call = c;
    if (c == PH_CALL_NONE || c == PH_CALL_INCOMING) s->owner = -1;
    update(s);
}

bool ws_answer(watches_t *s, int w)
{
    if (s->call != PH_CALL_INCOMING || s->owner >= 0 || s->w[w].view != PH_CALL_INCOMING) return false;     /* too late */
    take(s, w);
    return true;
}

bool ws_hangup(watches_t *s, int w)
{
    if (s->call == PH_CALL_INCOMING && s->owner < 0)
    {
        if (s->w[w].view == PH_CALL_INCOMING)
        {
            s->w[w].rejected = true;
            update(s);
        }
        return false;
    }
    return s->call != PH_CALL_NONE && w == s->owner;
}

bool ws_dial(watches_t *s, int w)
{
    if (s->call != PH_CALL_NONE || s->owner >= 0 || !s->w[w].up) return false;
    take(s, w);
    return true;
}

bool ws_is_owner(const watches_t *s, int w) { return w >= 0 && w == s->owner; }

bool ws_ready(const watches_t *s)
{
    if (s->owner >= 0) return s->w[s->owner].up;
    return ws_count(s) > 0;
}

int ws_count(const watches_t *s)
{
    int n = 0;
    for (int w = 0; w < MAX_B7; w++) n += s->w[w].up;
    return n;
}
