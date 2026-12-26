/* Hands-free gateway (the side of the telephone) for ONE watch: all AT commands of the watch and the answers. Pure C, tested on a PC. */
#ifndef AG_H
#define AG_H
#include <stdint.h>
#include <stdbool.h>
#include "phone_fsm.h"

typedef enum
{
    AG_READY,           /* start-up talk finished: the watch can be told about calls */
    AG_ANSWER, AG_HANGUP,
    AG_DIAL,            /* arg = what follows ATD, without the ';' */
    AG_REDIAL,
    AG_KEY,             /* arg[0] = key */
    AG_VOICE_WANTED,    /* the watch asks for the voice link; answer with ag_reply() */
    AG_CODEC_OK         /* the watch agrees: arg[0] = '1' normal voice, '2' = wide voice */
} ag_event_t;

typedef struct
{
    void (*send)(void *ctx, const char *text, int len);
    void (*event)(void *ctx, ag_event_t ev, const char *arg);
    bool (*call_text)(void *ctx, char *text, int size);     /* what follows "+CLCC: "; false = no call */
} ag_ops_t;

typedef struct
{
    const ag_ops_t *op;
    void *ctx;
    char  line[96];
    int   n;
    bool  ready, clip, codec_neg, msbc;
    uint8_t mask;               /* indicators that the watch wants to get */
    ph_call_t view;
    int   battery;
} ag_t;

void ag_init(ag_t *g, const ag_ops_t *op, void *ctx, int battery);  /* a new link */
void ag_rx(ag_t *g, const char *data, int n);                       /* bytes from the watch, any pieces */
void ag_reply(ag_t *g, bool ok);                                    /* OK or ERROR to ANSWER, DIAL, REDIAL, VOICE_WANTED */
void ag_show(ag_t *g, ph_call_t c);
void ag_ring(ag_t *g, const char *number);                          /* number NULL = not known, "" = hidden */
void ag_battery(ag_t *g, int level);                                /* 0..5 */
void ag_codec(ag_t *g, bool msbc);                                  /* propose a codec, then wait for AG_CODEC_OK */
#endif
