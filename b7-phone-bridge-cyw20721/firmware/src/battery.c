#include "battery.h"
#include "b7_config.h"
#include <string.h>

void bat_init(battery_t *b, void (*empty)(void))
{
    memset(b, 0, sizeof(*b));
    b->empty = empty;
}

void bat_tick(battery_t *b, uint32_t mv, bool usb)
{
    b->usb = usb;
    if (!mv) return;                                        /* no measurement yet */
    b->mv = b->mv ? (3 * b->mv + mv + 2) / 4 : mv;          /* a short dip during a call must not switch the board off */
    if (usb)
    {
        b->low = b->off = false;
        b->t_empty = 0;
        return;
    }
    b->low = b->mv < BAT_LOW_MV + (b->low ? 100 : 0);
    b->t_empty = b->mv < BAT_EMPTY_MV ? b->t_empty + 1 : 0;
    if (b->t_empty >= 10 && !b->off)
    {
        b->off = true;
        b->empty();
    }
}

bool bat_can_start(const battery_t *b) { return b->usb || b->mv >= BAT_START_MV; }

int bat_level(const battery_t *b)
{
    static const uint16_t v[5] = {3500, 3650, 3750, 3850, 4000};
    int n = 0;
    if (!b->mv) return 5;
    while (n < 5 && b->mv >= v[n]) n++;
    return n;
}
