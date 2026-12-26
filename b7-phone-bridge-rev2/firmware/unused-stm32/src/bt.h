/* Bluetooth: hands-free gateway (the "phone") for up to MAX_B7 watches */
#ifndef BT_H
#define BT_H
#include <stdint.h>
#include <stdbool.h>
#include "phone_fsm.h"

/* events for app.c */
typedef struct
{
    void (*connected)(int w, bool up, bool ready);
    void (*audio)(bool up);
    void (*answer)(int w);                          /* must call bt_reply() */
    void (*hangup)(int w);
    void (*dial)(int w, const char *number);        /* must call bt_reply() */
    void (*redial)(int w);                          /* must call bt_reply() */
    void (*key)(int w, char k);
    bool (*audio_allowed)(int w);
    bool (*current_call)(int w, char *text, int size);
    void (*pairing_done)(bool ok);
    uint32_t (*last_used)(int w);                   /* order of the saved list: higher = used later */
} bt_events_t;

void bt_init(const bt_events_t *ev);                /* before the Bluetooth chip is switched on */
void bt_power(bool on);
bool bt_working(void);
void bt_tick(bool busy);                            /* every 10 ms; busy = a call or ringing: no searching for lost watches */
int  bt_saved(void);                                /* number of saved watches */

void bt_reply(int w, bool ok);
void bt_show(int w, ph_call_t c);                   /* what this watch shall show */
void bt_ring(int w, const char *number);            /* RING; number NULL = not known, "" = hidden */
void bt_audio(int w, bool on);
void bt_battery(int level);
void bt_pair(void);
void bt_pair_stop(void);
void bt_clear(void);                                /* forget all watches */

/* small settings that must survive without power */
typedef struct { bool pol_known; char last_number[32]; } bt_settings_t;
extern bt_settings_t bt_settings;
void bt_save(void);
#endif
