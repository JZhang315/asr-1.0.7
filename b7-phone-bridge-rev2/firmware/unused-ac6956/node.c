#include "node.h"
#include <string.h>

#define READY_MS    1000        /* no CMER seen: the start-up talk is finished after this time */
#define CODEC_MS    1500        /* the watch must confirm the codec in this time */
#define VOICE_MS    6000        /* voice link must be open after this time */
#define PAIR_MS     60000

#define EACH(s) for (int s = 0; s < LINKS_PER_CHIP; s++)
static bool good(int s) { return s >= 0 && s < LINKS_PER_CHIP; }

typedef struct { node_t *n; int s; } who_t;

static void ag_send(void *ctx, const char *text)        /* ctx = the watch record; its place follows from the address */
{
    node_t *n = *(node_t **)ctx;
    node_watch_t *w = (node_watch_t *)((char *)ctx + sizeof(node_t *));
    (void)w;
    (void)n;
    (void)text;
}

void node_init(node_t *n, const node_ops_t *op, void (*event)(node_t *n, int s, node_event_t e, const char *arg), void *ctx)
{
    (void)ag_send;
    memset(n, 0, sizeof(*n));
    n->op = op;
    n->event = event;
    n->ctx = ctx;
}
