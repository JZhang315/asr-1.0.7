/* Outgoing calls: does the other telephone ring, and has the called person answered? Pure C, tested on a PC.

   A normal telephone line has no clear "answered" signal. The rules, in this order:
   1. The polarity of the line changes after dialling: answered. Exact, but only some telephone companies send it (it often
      must be ordered). When a line has shown it once, the board remembers this and uses rule 1 only.
   2. The ring-back tone was heard and then
      a) a voice is heard (0.3 s), or
      b) the next tone does not come in time: answered.
   3. No ring-back tone at all, but a voice for 1.6 s: answered.
   4. Nothing at all for ANSWER_UNKNOWN_S: the call counts as answered.
   Limit: music instead of the ring-back tone ("colour ring") looks like a voice to rules 2 and 3. */
#ifndef PROGRESS_H
#define PROGRESS_H
#include <stdint.h>
#include <stdbool.h>

typedef enum { PG_OFF, PG_WAIT, PG_RINGBACK, PG_ANSWERED } pg_state_t;
typedef enum { PG_BY_NONE, PG_BY_POLARITY, PG_BY_VOICE, PG_BY_TONE_END, PG_BY_TIME } pg_reason_t;

typedef struct
{
    pg_state_t st;
    pg_reason_t why;
    bool  pol_known;            /* this line signals the answer with the polarity: remember it between calls */
    bool  pol0;
    int   pol_ms;
    int   ms;                   /* since the last digit */
    int   on, off;              /* length of the present tone / pause, blocks of 40 ms */
    int   last_on;
    int   max_off;              /* longest pause between two ring-back tones */
    int   bursts;
    float voice;                /* blocks with voice, slowly forgotten */
    float floor;                /* noise of the line, dBFS */
    int   far_hang;
    float last_db;
    int   moving;
} progress_t;

void pg_start(progress_t *p, bool pol);                     /* the last digit has been sent */
void pg_stop(progress_t *p);
void pg_tick(progress_t *p, bool pol, int ms);              /* polarity input, about every 10 ms */
/* one block of 40 ms from the line, after the echo canceller. db, far_db = level from the line / from the watch, dBFS */
void pg_block(progress_t *p, bool tone, float db, float far_db);
#endif
