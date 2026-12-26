/* Caller number from the telephone line, while the line is not taken. Pure C, no SDK dependency, tested on a PC.
   Understands FSK (Bell 202 and V.23, 1200 baud, single and multiple data message format) and DTMF.
   8 kHz, 16 bit samples. */
#ifndef CID_H
#define CID_H
#include <stdint.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

#define CID_MAX     24

typedef enum { CID_NONE, CID_NUMBER, CID_HIDDEN } cid_result_t;     /* hidden: the caller or the network does not show it */

typedef struct
{
    float    sine[80];                      /* 1700 Hz, middle of the two FSK tones */
    float    h1[2][4];                      /* input filters */
    int      lo;
    float    ih[41], qh[41];
    int      hp;
    float    i1, q1, d1, d2, dprev;
    /* FSK bytes */
    float    t;                             /* samples since the start bit, < 0 = waiting */
    int      bit, val, mark;
    uint8_t  msg[96];
    int      n, len, gap;                   /* n = 0: waiting for a message */
    /* DTMF */
    float    win[160];
    int      wn;
    char     last, now;
    int      same, quiet;
    char     dig[CID_MAX + 1];
    int      dn;
    /* result */
    cid_result_t res;
    char     num[CID_MAX + 1];
    uint32_t age;                           /* samples since the result came */
} cid_t;

void cid_init(cid_t *c);
void cid_clear(cid_t *c);                               /* forget the result */
void cid_feed(cid_t *c, const int16_t *s, int n);
static inline uint32_t cid_age_ms(const cid_t *c) { return c->age / 8; }
#ifdef __cplusplus
}
#endif
#endif
