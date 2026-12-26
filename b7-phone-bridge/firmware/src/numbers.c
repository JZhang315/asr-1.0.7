#include "numbers.h"
#include "b7_config.h"
#include <string.h>

#define MAGIC   0xB701

static uint16_t checksum(const numbers_t *n)
{
    const uint8_t *p = (const uint8_t *)n->e;
    uint16_t s = 0x55AA;
    for (unsigned i = 0; i < sizeof(n->e); i++) s = (uint16_t)((s << 1 | s >> 15) + p[i]);
    return s;
}

void numbers_check(numbers_t *n)
{
    if (n->magic == MAGIC && n->sum == checksum(n)) return;
    memset(n, 0, sizeof(*n));
    n->magic = MAGIC;
    n->sum = checksum(n);
}

static int find(const numbers_t *n, const char *digits)
{
    for (int i = 0; i < NUM_COUNT; i++) if (!strcmp(n->e[i].digits, digits)) return i;
    return -1;
}

bool numbers_add(numbers_t *n, const char *digits, bool caller)
{
    int len = strlen(digits), i = len ? find(n, digits) : -1;
    if (len < 3 || len > NUM_LEN) return false;             /* too short: tones by accident */
    if (i >= 0 && n->e[i].caller) caller = true;            /* stays the number of a caller, also when we call back */
    if (!i && n->e[0].caller == caller) return false;       /* nothing new */
    if (i < 0) i = NUM_COUNT - 1;                           /* new: the oldest one goes; known: move it to the top */
    memmove(&n->e[1], &n->e[0], i * sizeof(n->e[0]));
    memset(&n->e[0], 0, sizeof(n->e[0]));
    memcpy(n->e[0].digits, digits, len);
    n->e[0].caller = caller;
    n->sum = checksum(n);
    return true;
}

bool numbers_line(const numbers_t *n, const char *digits, char *out, int size)
{
    const char *pre = "";
    if (!digits[0]) return false;
    int i = find(n, digits);
    if (*digits == '+')
    {
        pre = INTL_PREFIX;
        digits++;
    }
    else if (i >= 0 && n->e[i].caller && (int)strlen(digits) >= CALLBACK_PREFIX_LEN) pre = CALLBACK_PREFIX;
    if ((int)(strlen(LINE_PREFIX) + strlen(pre) + strlen(digits)) >= size) return false;
    strcpy(out, LINE_PREFIX);
    strcat(out, pre);
    strcat(out, digits);
    return true;
}
