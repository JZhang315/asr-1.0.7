/* Which watch rings and which watch has the call. Pure C, tested on a PC.
   - Every connected watch rings. The first one that answers gets the call; the others are told at once that the call is gone.
   - Reject on one watch silences only that watch.
   - Only the watch with the call can hang up, send number keys and have the voice link. */
#ifndef WATCHES_H
#define WATCHES_H
#include <stdint.h>
#include <stdbool.h>
#include "b7_config.h"
#include "phone_fsm.h"

typedef struct
{
    bool      up;           /* connected */
    bool      rejected;     /* does not want this incoming call */
    ph_call_t view;         /* what this watch was told */
    uint32_t  used;         /* higher = used later */
} watch_t;

typedef struct
{
    void (*show)(int w, ph_call_t c);       /* tell one watch; only called when something changes */
    watch_t w[MAX_B7];
    int owner;                              /* watch with the call, -1 = none */
    ph_call_t call;
    uint32_t stamp;
} watches_t;

void ws_init(watches_t *s, void (*show)(int w, ph_call_t c));
void ws_connected(watches_t *s, int w, bool up);
void ws_call(watches_t *s, ph_call_t c);        /* the state of the line has changed */
bool ws_answer(watches_t *s, int w);            /* true = this watch gets the call: answer the line now */
bool ws_hangup(watches_t *s, int w);            /* true = release the line. false = nothing, or only this watch stops ringing */
bool ws_dial(watches_t *s, int w);              /* true = this watch may dial */
bool ws_is_owner(const watches_t *s, int w);
bool ws_ready(const watches_t *s);              /* the watch with the call is connected; without a call: any watch */
int  ws_count(const watches_t *s);
#endif
