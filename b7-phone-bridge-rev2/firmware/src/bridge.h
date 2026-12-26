/* The whole behaviour of the board without any chip or Bluetooth library. Pure C, tested on a PC.
   Joins the call logic, the watches, the caller number, the answer detection and the battery.

   The chip side (Bluetooth library, pins, flash) does two things:
     1. fills in bridge_ops_t: what the bridge wants
     2. calls the bridge_...() functions: what has happened
   All bridge_ functions must be called from one task. Watches have fixed numbers 0 .. MAX_B7-1 (places in the saved list). */
#ifndef BRIDGE_H
#define BRIDGE_H
#include <stdint.h>
#include <stdbool.h>
#include "b7_config.h"
#include "phone_fsm.h"

typedef struct                  /* keep in flash */
{
    bool pol_known;             /* this telephone line signals the answer with the polarity */
    char last_number[32];       /* redial */
} bridge_saved_t;

typedef struct
{
    /* board */
    void (*hook)(bool off_hook);            /* take the telephone line; also the supply of the voice amplifier */
    void (*led)(bool on);
    void (*off)(void);                      /* switch off; the button is free when this is called */
    void (*flash_mode)(void);
    void (*save)(const bridge_saved_t *s);
    /* Bluetooth */
    void (*show)(int w, ph_call_t c);       /* HFP indicators of this watch only: call = (c == ACTIVE); callsetup = 1 incoming, 2 dialling, 3 alerting */
    void (*ring)(int w, const char *number);/* RING, and +CLIP if number is not NULL ("" = hidden number) */
    void (*reply)(int w, bool ok);          /* OK or ERROR to the last command of this watch */
    void (*voice)(int w, bool on);          /* open the voice link to this watch / close the voice link (w = -1: any) */
    void (*pair)(void);                     /* search for one more watch, keep the others; then call bridge_pairing_done() */
    void (*forget_all)(void);
} bridge_ops_t;

typedef struct                  /* inputs, every 10 ms */
{
    uint16_t ring_edges;        /* falling edges of the ring detector since the last call */
    bool     key;               /* button pressed */
    bool     usb;               /* USB 5 V present */
    bool     polarity;          /* line polarity; only used off-hook */
    uint16_t battery_mv;        /* 0 = no new measurement */
} bridge_in_t;

void bridge_init(const bridge_ops_t *ops, const bridge_saved_t *saved);
void bridge_tick(const bridge_in_t *in);
bool bridge_bt_start(void);                     /* true = enough energy and button free: switch Bluetooth on */
void bridge_bt_ready(bool any_saved);           /* Bluetooth is running. No saved watch: the bridge starts a search */

void bridge_connected(int w, bool up);
void bridge_voice(bool up);                     /* the voice link is open / closed */
void bridge_answer(int w);                      /* ATA            (answered with ops->reply) */
void bridge_hangup(int w);                      /* AT+CHUP        (reply OK yourself) */
void bridge_dial(int w, const char *number);    /* ATD<number>;   (answered with ops->reply) */
void bridge_redial(int w);                      /* AT+BLDN        (answered with ops->reply) */
void bridge_key(int w, char k);                 /* AT+VTS         (reply OK yourself) */
void bridge_pairing_done(void);

bool bridge_voice_allowed(int w);               /* may this watch have the voice link? Refuse all others (AT+BCC, incoming SCO) */
bool bridge_current_call(int w, char *text, int size);  /* what follows "+CLCC: " for this watch; false = no call */
bool bridge_busy(void);                         /* call or ringing: do not search for lost watches now */
uint32_t bridge_last_used(int w);               /* higher = used later: the lowest one is dropped when the list is full */
int  bridge_battery_level(void);                /* 0..5 for the "battchg" indicator */
#endif
