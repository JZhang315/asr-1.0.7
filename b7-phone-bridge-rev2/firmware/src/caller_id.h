/* Caller number from the telephone line, on-hook. Pure C, tested on a PC. Input: 8 kHz, 16 bit.
   - FSK 1200 baud: Bell 202 (USA, China, ...) and V.23 (Europe); single (SDMF) and multiple (MDMF) data message, with checksum
   - DTMF: D or A ... C or # (India, Taiwan, Brazil, Netherlands, Nordic countries, some Chinese lines)
   Before the first ring or between two rings makes no difference here. */
#ifndef CALLER_ID_H
#define CALLER_ID_H
#include <stdint.h>
#include <stdbool.h>

typedef enum { CID_NONE, CID_NUMBER, CID_HIDDEN } cid_kind_t;

typedef struct          /* one FSK receiver */
{
    float  osc[4], rot[4];      /* oscillators mark and space (cos, sin), and their step */
    float  mi[8], mq[8], si[8], sq[8];
    float  smi, smq, ssi, ssq;
    int    i;
    float  d1;                  /* last discriminator value */
    bool   carrier;
    int    bit;                 /* -1 = waiting for a start bit, 0..9 = bit number */
    float  t;                   /* samples until the middle of the next bit */
    uint8_t byte;
    int    idle;                /* samples since the last byte */
    uint8_t msg[260];
    int    weak;                /* bits of this message that could be wrong */
    int    n;                   /* bytes in msg, 0 = waiting for the message type */
} cid_fsk_t;

typedef struct
{
    cid_fsk_t f[2];
    /* DTMF */
    int16_t buf[204];
    int     bn;
    int     last, same, gone;   /* key of the last window, equal windows, windows without key */
    bool    counted;
    char    digits[24], start;
    int     dn, quiet;
    /* result */
    cid_kind_t kind;
    char    number[24];
} caller_id_t;

void cid_init(caller_id_t *c);
void cid_feed(caller_id_t *c, const int16_t *x, int n);
/* CID_NONE = nothing new. Otherwise the number (at least 24 bytes) is copied and the result is cleared. */
cid_kind_t cid_get(caller_id_t *c, char *number);
#endif
