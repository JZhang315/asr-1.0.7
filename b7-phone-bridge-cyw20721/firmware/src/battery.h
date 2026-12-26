/* Battery logic: low battery, switch off. Charging is not done here. Pure C, tested on a PC. */
#ifndef BATTERY_H
#define BATTERY_H
#include <stdint.h>
#include <stdbool.h>

typedef struct
{
    void (*empty)(void);        /* battery is empty: switch the board off */
    uint32_t mv;                /* filtered voltage, 0 = not measured yet */
    uint32_t t_empty;           /* seconds below the limit */
    bool usb, low, off;
} battery_t;

void bat_init(battery_t *b, void (*empty)(void));
void bat_tick(battery_t *b, uint32_t mv, bool usb);     /* call once per second */
bool bat_can_start(const battery_t *b);                 /* enough energy to switch Bluetooth on */
int  bat_level(const battery_t *b);                     /* 0..5, shown on the watches */
#endif
