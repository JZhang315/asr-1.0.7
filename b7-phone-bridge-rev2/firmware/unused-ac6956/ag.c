#include "ag.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* order of the indicators in the library: 1 service, 2 call, 3 callsetup, 4 callheld, 5 signal, 6 battchg */

static void send(ag_t *g, const char *s)
{
    char b[80];
    int n = snprintf(b, sizeof(b), "\r\n%s\r\n", s);
    if (n > 0 && n < (int)sizeof(b)) g->send(g->ctx, b);
}

void ag_init(ag_t *g, void (*send_)(void *ctx, const char *text), void *ctx)
{
    memset(g, 0, sizeof(*g));
    g->send = send_;
    g->ctx = ctx;
    g->battery = 5;
}

void ag_reply(ag_t *g, bool ok) { send(g, ok ? "OK" : "ERROR"); }

static int setup(ph_call_t c) { return c == PH_CALL_INCOMING ? 1 : c == PH_CALL_DIALING ? 2 : c == PH_CALL_ALERTING ? 3 : 0; }

void ag_show(ag_t *g, ph_call_t c)
{
    char b[16];
    ph_call_t old = g->view;
    g->view = c;
    if ((old == PH_CALL_ACTIVE) != (c == PH_CALL_ACTIVE)) send(g, c == PH_CALL_ACTIVE ? "+CIEV: 2,1" : "+CIEV: 2,0");
    if (setup(old) != setup(c))
    {
        snprintf(b, sizeof(b), "+CIEV: 3,%d", setup(c));
        send(g, b);
    }
}

void ag_number(ag_t *g, const char *number, bool outgoing)
{
    g->outgoing = outgoing;
    g->number_known = number != NULL;
    g->number[0] = 0;
    if (number) strncat(g->number, number, sizeof(g->number) - 1);
}

static int type(const ag_t *g) { return !g->number[0] ? 128 : g->number[0] == '+' ? 145 : 129; }

void ag_ring(ag_t *g)
{
    char b[60];
    if (g->view != PH_CALL_INCOMING) return;
    send(g, "RING");
    if (!g->clip || !g->number_known) return;
    snprintf(b, sizeof(b), "+CLIP: \"%s\",%d", g->number, type(g));
    send(g, b);
}

void ag_codec(ag_t *g, bool msbc) { send(g, msbc ? "+BCS: 2" : "+BCS: 1"); }

void ag_battery(ag_t *g, int level)
{
    char b[16];
    if (level == g->battery) return;
    g->battery = level;
    snprintf(b, sizeof(b), "+CIEV: 6,%d", level);
    if (g->ready) send(g, b);
}

static bool is(const char **p, int *n, const char *cmd)
{
    int k = (int)strlen(cmd);
    if (*n < k || memcmp(*p, cmd, k)) return false;
    *p += k;
    *n -= k;
    return true;
}

bool ag_line(ag_t *g, const char *p, int n, ag_event_t *ev, char *arg)
{
    char b[70];
    *ev = AG_NONE;
    arg[0] = 0;
    while (n && (p[n - 1] == '\r' || p[n - 1] == '\n')) n--;

    /* answered by the library, but we must know them */
    if (is(&p, &n, "AT+BRSF=")) { g->codec_neg = atoi(p) & 0x80; return false; }
    if (is(&p, &n, "AT+BAC="))
    {
        g->msbc = false;
        for (int i = 0; i < n; i++) if (p[i] == '2') g->msbc = true;
        return false;
    }
    if (is(&p, &n, "AT+CMER"))
    {
        g->ready = true;
        *ev = AG_READY;
        return false;
    }
    if (is(&p, &n, "AT+CLIP=")) { g->clip = n && *p == '1'; return false; }

    if (is(&p, &n, "AT+CIND?"))
    {
        snprintf(b, sizeof(b), "+CIND: 1,%d,%d,0,5,%d", g->view == PH_CALL_ACTIVE, setup(g->view), g->battery);
        send(g, b);
        ag_reply(g, true);
        return true;
    }
    if (is(&p, &n, "AT+CLCC"))
    {
        static const int8_t status[] = {[PH_CALL_INCOMING] = 4, [PH_CALL_DIALING] = 2, [PH_CALL_ALERTING] = 3, [PH_CALL_ACTIVE] = 0};
        if (g->view != PH_CALL_NONE)
        {
            int k = snprintf(b, sizeof(b), "+CLCC: 1,%d,%d,0,0", !g->outgoing, status[g->view]);
            if (g->number_known && g->number[0]) snprintf(b + k, sizeof(b) - k, ",\"%s\",%d", g->number, type(g));
            send(g, b);
        }
        ag_reply(g, true);
        return true;
    }
    if (is(&p, &n, "ATA")) { *ev = AG_ANSWER; return true; }
    if (is(&p, &n, "AT+CHUP")) { ag_reply(g, true); *ev = AG_HANGUP; return true; }
    if (is(&p, &n, "ATD"))
    {
        int k = 0;
        for (; n && *p != ';' && k < 31; p++, n--) arg[k++] = *p;
        arg[k] = 0;
        *ev = AG_DIAL;
        return true;
    }
    if (is(&p, &n, "AT+BLDN")) { *ev = AG_REDIAL; return true; }
    if (is(&p, &n, "AT+VTS="))
    {
        bool ok = n && strchr("0123456789*#ABCD", *p) && *p;
        ag_reply(g, ok);
        if (ok) { arg[0] = *p; arg[1] = 0; *ev = AG_KEY; }
        return true;
    }
    if (is(&p, &n, "AT+BCC")) { *ev = AG_VOICE_WANTED; return true; }
    if (is(&p, &n, "AT+BCS="))
    {
        ag_reply(g, true);
        arg[0] = n ? *p : '1';
        arg[1] = 0;
        *ev = AG_CODEC_OK;
        return true;
    }
    if (is(&p, &n, "AT+CHLD=?") || is(&p, &n, "AT+CNUM")) { ag_reply(g, true); return true; }
    if (is(&p, &n, "AT+CHLD=") || is(&p, &n, "AT+BTRH=") || is(&p, &n, "AT+BVRA=")) { ag_reply(g, false); return true; }   /* only one call, no voice assistant */
    return false;
}
