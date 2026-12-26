/* The watches of ONE chip: every chip (A, B, C, D) runs this. Pure C, tested on a PC.
   Up: tells the bridge (chip A: directly, B-D: over the bus) what the watches want.
   Down: does what the bridge wants: show, ring, reply, voice link, pairing. */
#ifndef NODE_H
#define NODE_H
#include <stdint.h>
#include <stdbool.h>
#include "b7_config.h"
#include "ag.h"

typedef enum { NE_NONE, NE_ANSWER, NE_HANGUP, NE_DIAL, NE_REDIAL, NE_KEY, NE_PAIRED } node_event_t;

typedef struct                          /* the chip and its Bluetooth library. All calls name the watch by its place s = 0, 1 */
{
    void (*send)(int s, const char *text);
    void (*voice_open)(int s, bool msbc);
    void (*voice_close)(int s);
    void (*search)(void);               /* look for one new watch, then node_paired() or node_pair_failed() */
    void (*forget)(int s);              /* disconnect, delete address and key */
} node_ops_t;

typedef struct
{
    ag_t  ag;
    bool  saved, open, up;              /* in the list / connected / start-up talk finished */
    uint32_t t_open;
    /* voice link */
    bool  want, voice, ask_codec, asked, cvsd;      /* ask_codec: +BCS must be sent; cvsd: mSBC did not work */
    uint32_t t_voice;
} node_watch_t;

typedef struct node
{
    const node_ops_t *op;
    void (*event)(struct node *n, int s, node_event_t e, const char *arg);
    void *ctx;
    node_watch_t w[LINKS_PER_CHIP];
    uint32_t t_pair;
} node_t;

void node_init(node_t *n, const node_ops_t *op, void (*event)(node_t *n, int s, node_event_t e, const char *arg), void *ctx);
void node_tick(node_t *n);                                  /* every 10 ms */

/* from the bridge */
void node_show(node_t *n, int s, ph_call_t c);
void node_number(node_t *n, const char *number, bool outgoing);     /* before node_show / node_ring */
void node_ring(node_t *n, int s);
void node_reply(node_t *n, int s, bool ok);
void node_voice(node_t *n, int s, bool on);                 /* s = -1: close all */
void node_battery(node_t *n, int level);
bool node_pair(node_t *n, int replace);                     /* replace = place that may be emptied if there is no free one, or -1 */
void node_forget(node_t *n, int s);                         /* s = -1: all */
void node_reset(node_t *n);                                 /* bridge is gone: no call, no voice link */

/* from the Bluetooth library */
void node_saved(node_t *n, int s, bool saved);
void node_open(node_t *n, int s, bool open);                /* control channel open / closed */
bool node_line(node_t *n, int s, const char *line, int len);        /* true = done here */
void node_voice_up(node_t *n, int s, bool up);              /* up = false also when opening failed */
void node_paired(node_t *n, int s);
void node_pair_failed(node_t *n);

bool node_up(const node_t *n, int s);
bool node_voice_on(const node_t *n, int s);
bool node_pairing(const node_t *n);
bool node_voice_allowed(const node_t *n, int s);            /* incoming voice link of this watch */
#endif
