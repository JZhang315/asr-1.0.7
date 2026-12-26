/* Battery logic: charging, low battery, switch off. Pure C, no SDK dependency, tested on a PC.
   The voltages and currents are in b7_config.h. */
#ifndef BATTERY_H
#define BATTERY_H
#include <stdint.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
    BAT_DISCHARGE,      /* no USB: running from the battery */
    BAT_PRE,            /* very empty: small current first */
    BAT_CHARGE,         /* normal charging */
    BAT_HOLD,           /* full: the charger holds the voltage and feeds the board */
    BAT_FAULT           /* something is wrong: charger off until USB is unplugged */
} bat_state_t;

typedef struct
{
    void (*charge)(int ma);     /* 0 = charger off */
    void (*empty)(void);        /* battery is empty: switch the board off */
} bat_ops_t;

typedef struct
{
    const bat_ops_t *op;
    bat_state_t st;
    uint32_t mv;                /* filtered voltage, 0 = not measured yet */
    uint32_t t_state;           /* seconds in this state */
    uint32_t t_cond;            /* seconds that the condition for the next state is true */
    bool low, off;
} battery_t;

void bat_init(battery_t *b, const bat_ops_t *op);
void bat_tick(battery_t *b, uint32_t mv, bool usb);     /* call once per second */
bool bat_can_start(const battery_t *b);                 /* enough energy to switch Bluetooth on */
#ifdef __cplusplus
}
#endif
#endif
