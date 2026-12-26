#include "ag.h"
#include "b7_config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* what this gateway can do: reject a call, list of calls, choice of the voice codec */
#define FEATURES        (0x20 | 0x40 | 0x200)
#define HF_CODEC_NEG    0x80

/* indicators, numbered from 1 in this order */
#define IND_LIST        "+CIND: (\"call\",(0,1)),(\"callsetup\",(0-3)),(\"callheld\",(0-2)),(\"service\",(0,1)),(\"battchg\",(0-5)),(\"signal\",(0-5)),(\"roam\",(0,1))"
enum { I_CALL = 1, I_SETUP, I_HELD, I_SERVICE, I_BATT, I_SIGNAL, I_ROAM };

static void put(ag_t *g, const char *s)
{
    char b[200];
    int n = snprintf(b, sizeof(b), "\r\n%s\r\n", s);
    if (n > 0 && n < (int)sizeof(b)) g->op->send(g->ctx, b, n);
}

static void ind(ag_t *g, int i, int v)
{
    char b[20];
    if (!g->ready || !(g->mask & (1 << i))) return;
    snprintf(b, sizeof(b), "+CIEV: %d,%d", i, v);
    put(g, b);
}

static int setup(ph_call_t c) { return c == PH_CALL_INCOMING ? 1 : c == PH_CALL_DIALING ? 2 : c == PH_CALL_ALERTING ? 3 : 0; }

void ag_init(ag_t *g, const ag_ops_t *op, void *ctx, int battery)
{
    memset(g, 0, sizeof(*g));
    g->op = op;
    g->ctx = ctx;
    g->battery = battery;
    g->mask = 0xFE;
}

void ag_reply(ag_t *g, bool ok) { put(g, ok ? "OK" : "ERROR"); }

void ag_show(ag_t *g, ph_call_t c)
{
    ph_call_t old = g->view;
    g->view = c;
    if ((old == PH_CALL_ACTIVE) != (c == PH_CALL_ACTIVE)) ind(g, I_CALL, c == PH_CALL_ACTIVE);
    if (setup(old) != setup(c)) ind(g, I_SETUP, setup(c));
}

void ag_ring(ag_t *g, const char *number)
{
    char b[64];
    if (!g->ready || g->view != PH_CALL_INCOMING) return;
    put(g, "RING");
    if (!g->clip || !number) return;
    snprintf(b, sizeof(b), "+CLIP: \"%.31s\",%d", number, !number[0] ? 128 : number[0] == '+' ? 145 : 129);
    put(g, b);
}

void ag_battery(ag_t *g, int level)
{
    if (level == g->battery) return;
    g->battery = level;
    ind(g, I_BATT, level);
}

void ag_codec(ag_t *g, bool msbc) { put(g, msbc ? "+BCS: 2" : "+BCS: 1"); }

static void ready(ag_t *g)
{
    if (g->ready) return;
    g->ready = true;
    g->op->event(g->ctx, AG_READY, "");
}

static const char *after(const char *p, const char *cmd)
{
    size_t k = strlen(cmd);
    return strncmp(p, cmd, k) ? NULL : p + k;
}

static void command(ag_t *g, const char *c)
{
    const char *p;
    char b[96];
#define EV(e, a)    g->op->event(g->ctx, e, a)
#define OK()        ag_reply(g, true)

    if ((p = after(c, "+BRSF=")))
    {
        g->codec_neg = atoi(p) & HF_CODEC_NEG;
        snprintf(b, sizeof(b), "+BRSF: %d", FEATURES);
        put(g, b);
        OK();
    }
    else if ((p = after(c, "+BAC=")))
    {
        g->msbc = false;
        for (; *p; p++) if (p[0] == '2' && (p[1] == ',' || !p[1]) && (p[-1] == ',' || p[-1] == '=')) g->msbc = true;
        OK();
    }
    else if (!strcmp(c, "+CIND=?")) { put(g, IND_LIST); OK(); }
    else if (!strcmp(c, "+CIND?"))
    {
        snprintf(b, sizeof(b), "+CIND: %d,%d,0,1,%d,5,0", g->view == PH_CALL_ACTIVE, setup(g->view), g->battery);
        put(g, b);
        OK();
    }
    else if ((p = after(c, "+CMER=")))              /* 3,0,0,1: from now on report changes. This ends the start-up talk */
    {
        OK();
        if (*p && p[strlen(p) - 1] != '0') ready(g);
    }
    else if (!strcmp(c, "+CHLD=?")) { put(g, "+CHLD: 0"); OK(); }
    else if ((p = after(c, "+BIA=")))
    {
        for (int i = 1; i <= I_ROAM; i++)
        {
            if (*p == '0' && i > I_HELD) g->mask &= ~(1 << i);     /* call, callsetup, callheld are always reported */
            if (*p == '1') g->mask |= 1 << i;
            if (*p == '0' || *p == '1') p++;
            if (*p == ',') p++;
        }
        OK();
    }
    else if ((p = after(c, "+CLIP="))) { g->clip = *p == '1'; OK(); }
    else if (!strcmp(c, "+CLCC"))
    {
        char t[72];
        if (g->op->call_text(g->ctx, t, sizeof(t)))
        {
            snprintf(b, sizeof(b), "+CLCC: %s", t);
            put(g, b);
        }
        OK();
    }
    else if (!strcmp(c, "A")) EV(AG_ANSWER, "");
    else if (!strcmp(c, "+CHUP")) { OK(); EV(AG_HANGUP, ""); }
    else if (!strcmp(c, "+BLDN")) EV(AG_REDIAL, "");
    else if (c[0] == 'D')
    {
        int k = 0;
        for (p = c + 1; *p && *p != ';' && k < 40; p++) b[k++] = *p;
        b[k] = 0;
        EV(AG_DIAL, b);
    }
    else if ((p = after(c, "+VTS=")))
    {
        bool ok = *p && strchr("0123456789*#ABCD", *p);
        ag_reply(g, ok);
        if (ok) { b[0] = *p; b[1] = 0; EV(AG_KEY, b); }
    }
    else if (!strcmp(c, "+BCC")) EV(AG_VOICE_WANTED, "");
    else if ((p = after(c, "+BCS=")))
    {
        bool ok = (*p == '1' || (*p == '2' && g->msbc)) && !p[1];
        ag_reply(g, ok);
        if (ok) EV(AG_CODEC_OK, p);
    }
    else if (!strcmp(c, "+COPS?")) { put(g, "+COPS: 0,0,\"TELEPHONE\""); OK(); }
    else if (after(c, "+COPS=") || after(c, "+VGS=") || after(c, "+VGM=") || after(c, "+CCWA=") || after(c, "+CMEE=") || after(c, "+NREC=") || !strcmp(c, "+CNUM") || !c[0]) OK();
    else ag_reply(g, false);                        /* voice dialling, HF indicators, commands of the maker: not here */
}

void ag_rx(ag_t *g, const char *data, int n)
{
    for (int i = 0; i < n; i++)
    {
        char c = data[i];
        if (c == '\n' || c == 0) continue;
        if (c != '\r')
        {
            if (g->n < (int)sizeof(g->line) - 1) g->line[g->n++] = c;
            continue;
        }
        g->line[g->n] = 0;
        g->n = 0;
        if (!g->line[0]) continue;
        if ((g->line[0] == 'A' || g->line[0] == 'a') && (g->line[1] == 'T' || g->line[1] == 't')) command(g, g->line + 2);
        else ag_reply(g, false);
    }
}
