#include "battery.h"
#include "b7_config.h"
#include <string.h>

static void go(battery_t *b, bat_state_t s, int ma)
{
    b->st = s;
    b->t_state = b->t_cond = 0;
    b->op->charge(ma);
}

/* true when c has been true for sec seconds without a break */
static bool held(battery_t *b, bool c, uint32_t sec)
{
    b->t_cond = c ? b->t_cond + 1 : 0;
    return b->t_cond >= sec;
}

void bat_init(battery_t *b, const bat_ops_t *op)
{
    memset(b, 0, sizeof(*b));
    b->op = op;
    op->charge(0);
}

void bat_tick(battery_t *b, uint32_t mv, bool usb)
{
    if (!mv) return;                                        /* no measurement yet */
    b->mv = b->mv ? (3 * b->mv + mv + 2) / 4 : mv;          /* a short dip during a call must not switch the board off */
    b->t_state++;

    if (!usb)
    {
        if (b->st != BAT_DISCHARGE) go(b, BAT_DISCHARGE, 0);
        b->low = b->mv < BAT_LOW_MV + (b->low ? 100 : 0);
        if (held(b, b->mv < BAT_EMPTY_MV, 10) && !b->off)
        {
            b->off = true;
            b->op->empty();
        }
        return;
    }
    b->low = b->off = false;

    switch (b->st)
    {
    case BAT_DISCHARGE:                                     /* USB was plugged in */
        if (b->mv < BAT_PRE_MV) go(b, BAT_PRE, BAT_PRE_MA);
        else go(b, BAT_CHARGE, BAT_CHARGE_MA);
        break;
    case BAT_PRE:
        if (held(b, b->mv >= BAT_PRE_MV + 50, 5)) go(b, BAT_CHARGE, BAT_CHARGE_MA);
        else if (b->t_state >= BAT_PRE_MAX_S) go(b, BAT_FAULT, 0);      /* the cell does not recover */
        break;
    case BAT_CHARGE:
        if (held(b, b->mv >= BAT_FULL_MV - 120, 60)) go(b, BAT_HOLD, BAT_CHARGE_MA);
        else if (b->t_state >= BAT_CHARGE_MAX_S) go(b, BAT_FAULT, 0);   /* never gets full */
        break;
    case BAT_HOLD:
        if (held(b, b->mv < BAT_FULL_MV - 250, 60))         /* the charger has stopped by itself: start it again */
        {
            b->op->charge(0);
            go(b, BAT_CHARGE, BAT_CHARGE_MA);
        }
        break;
    default:
        break;
    }
    if (b->st != BAT_FAULT && b->mv > BAT_FULL_MV + 200) go(b, BAT_FAULT, 0);
}

bool bat_can_start(const battery_t *b)
{
    if (b->st == BAT_DISCHARGE) return b->mv >= BAT_START_MV;
    return (b->st == BAT_CHARGE || b->st == BAT_HOLD) && b->mv >= BAT_START_MV - 100;
}
