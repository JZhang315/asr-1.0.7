/* The last telephone numbers: callers and dialled numbers. Pure C, no SDK dependency, tested on a PC. */
#ifndef NUMBERS_H
#define NUMBERS_H
#include <stdint.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

#define NUM_LEN     24
#define NUM_COUNT   10

typedef struct
{
    uint16_t magic, sum;
    struct
    {
        char    digits[NUM_LEN + 1];        /* as the telephone company or the headset sent it */
        uint8_t caller;                     /* 1 = this person called us, 0 = we dialled it */
    } e[NUM_COUNT];                         /* 0 = newest */
} numbers_t;                                /* stored in flash as it is */

void numbers_check(numbers_t *n);                                   /* after reading from flash: empties a damaged list */
bool numbers_add(numbers_t *n, const char *digits, bool caller);    /* true = changed, store it */
/* What to send to the telephone line for a number from the headset or from the list: adds the prefixes of b7_config.h.
   A number that once called us gets the prefix for calling back. false = no number, or too long. */
bool numbers_line(const numbers_t *n, const char *digits, char *out, int size);
#ifdef __cplusplus
}
#endif
#endif
