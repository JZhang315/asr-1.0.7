/* Hands-free gateway, call part, for ONE watch: AT commands of the watch and the answers to it. Pure C, tested on a PC.
   The start-up talk (BRSF, CIND=?, CMER, BIA, ...) is done by the Jieli library; the call commands are done here, because the
   library knows only one call state for all watches. */
#ifndef AG_H
#define AG_H
#include <stdint.h>
#include <stdbool.h>
#include "phone_fsm.h"

typedef enum { AG_NONE, AG_READY, AG_ANSWER, AG_HANGUP, AG_DIAL, AG_REDIAL, AG_KEY, AG_VOICE_WANTED, AG_CODEC_OK } ag_event_t;

typedef struct
{
    void (*send)(void *ctx, const char *text);      /* send this text to the watch */
    void *ctx;
    bool  ready;                /* start-up talk finished */
    bool  clip;                 /* watch wants to see numbers */
    bool  codec_neg, msbc;      /* watch can choose the codec / can do mSBC */
    ph_call_t view;
    bool  outgoing, number_known;
    char  number[32];
    int   battery;
} ag_t;

void ag_init(ag_t *g, void (*send)(void *ctx, const char *text), void *ctx);
/* One line from the watch, without line end. *ev and arg (at least 32 bytes) tell what the watch wants.
   true = done here, false = the library must answer it. */
bool ag_line(ag_t *g, const char *line, int len, ag_event_t *ev, char *arg);
void ag_reply(ag_t *g, bool ok);
void ag_show(ag_t *g, ph_call_t c);
void ag_number(ag_t *g, const char *number, bool outgoing);     /* NULL = not known, "" = hidden */
void ag_ring(ag_t *g);
void ag_codec(ag_t *g, bool msbc);                              /* +BCS: then wait for AG_CODEC_OK */
void ag_battery(ag_t *g, int level);
#endif
