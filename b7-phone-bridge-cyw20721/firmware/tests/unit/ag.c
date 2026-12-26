#include "t.h"
#include "ag.h"
static char out[2000], log_[400];
static void snd(void *c, const char *t, int n) { (void)c; strncat(out, t, n); }
static void evt(void *c, ag_event_t e, const char *a) { (void)c; char b[60]; snprintf(b, sizeof(b), "%d:%s ", e, a); strcat(log_, b); }
static bool in_call; static bool txt(void *c, char *t, int n) { (void)c; if (in_call) snprintf(t, n, "1,1,4,0,0,\"123\",129"); return in_call; }
static const ag_ops_t op = {snd, evt, txt};
static ag_t g;
static const char *say(const char *s) { out[0] = log_[0] = 0; ag_rx(&g, s, strlen(s)); return out; }
#define HAS(x) (strstr(out, x) != NULL)
static bool only(const char *x) { char b[300]; snprintf(b, sizeof(b), "\r\n%s\r\n", x); return !strcmp(out, b); }
int main(void)
{
    ag_init(&g, &op, NULL, 4);
    say("AT+BRSF=191\r"); CHECK(HAS("+BRSF: 608") && HAS("\r\nOK\r\n") && g.codec_neg, "BRSF: list of functions; the watch can choose the codec");
    say("AT+BAC=1,2\r"); CHECK(only("OK") && g.msbc, "BAC with wide voice");
    say("AT+BAC=1\r"); CHECK(!g.msbc, "BAC without wide voice"); say("AT+BAC=1,12\r"); CHECK(!g.msbc, "codec 12 is not codec 2"); say("AT+BAC=2,1\r"); CHECK(g.msbc, "other order");
    say("AT+CIND=?\r"); CHECK(HAS("(\"call\",(0,1)),(\"callsetup\",(0-3))"), "list of indicators");
    say("AT+CIND?\r"); CHECK(HAS("+CIND: 0,0,0,1,4,5,0\r\n"), "values of the indicators");
    out[0] = 0; ag_show(&g, PH_CALL_INCOMING); CHECK(!out[0] && g.view == PH_CALL_INCOMING, "before the start-up talk ends nothing is reported"); ag_show(&g, PH_CALL_NONE);
    say("AT+CMER=3,0,0,1\r"); CHECK(only("OK") && !strcmp(log_, "0: "), "CMER ends the start-up talk"); say("AT+CMER=3,0,0,1\r"); CHECK(!log_[0], "only once");
    out[0] = 0; ag_show(&g, PH_CALL_INCOMING); CHECK(only("+CIEV: 2,1"), "incoming call: callsetup 1");
    out[0] = 0; ag_ring(&g, "123"); CHECK(only("RING"), "RING without number: the watch did not ask for it");
    say("AT+CLIP=1\r"); out[0] = 0; ag_ring(&g, "+49123"); CHECK(HAS("RING") && HAS("+CLIP: \"+49123\",145"), "RING with international number");
    out[0] = 0; ag_ring(&g, "0123"); CHECK(HAS("+CLIP: \"0123\",129"), "national number"); out[0] = 0; ag_ring(&g, ""); CHECK(HAS("+CLIP: \"\",128"), "hidden number"); out[0] = 0; ag_ring(&g, NULL); CHECK(only("RING"), "number not known");
    out[0] = 0; ag_ring(&g, "0123456789012345678901234567890123456789"); CHECK(HAS("+CLIP: \"0123456789012345678901234567890\",129"), "very long number is cut");
    in_call = true; say("AT+CLCC\r"); CHECK(HAS("+CLCC: 1,1,4,0,0,\"123\",129") && HAS("OK"), "list of calls"); in_call = false; say("AT+CLCC\r"); CHECK(only("OK"), "empty list of calls");
    say("ATA\r"); CHECK(!strcmp(log_, "1: ") && !out[0], "ATA: the bridge answers later"); ag_reply(&g, true); CHECK(only("OK"), "OK");
    out[0] = 0; ag_show(&g, PH_CALL_ACTIVE); CHECK(HAS("+CIEV: 1,1") && HAS("+CIEV: 2,0") && strstr(out, "1,1") < strstr(out, "2,0"), "call starts: call 1, then callsetup 0");
    say("AT+VTS=5\r"); CHECK(only("OK") && !strcmp(log_, "5:5 "), "number key"); say("AT+VTS=x\r"); CHECK(only("ERROR") && !log_[0], "wrong key"); say("AT+VTS=\r"); CHECK(only("ERROR"), "no key");
    say("AT+CHUP\r"); CHECK(only("OK") && !strcmp(log_, "2: "), "hang up"); out[0] = 0; ag_show(&g, PH_CALL_NONE); CHECK(only("+CIEV: 1,0"), "call ends");
    say("ATD0301234;\r"); CHECK(!strcmp(log_, "3:0301234 "), "dial"); say("ATD>5;\r"); CHECK(!strcmp(log_, "3:>5 "), "memory dialling is passed on"); say("ATD\r"); CHECK(!strcmp(log_, "3: "), "dial without number");
    say("AT+BLDN\r"); CHECK(!strcmp(log_, "4: "), "redial");
    out[0] = 0; ag_show(&g, PH_CALL_DIALING); CHECK(only("+CIEV: 2,2"), "dialling"); out[0] = 0; ag_show(&g, PH_CALL_ALERTING); CHECK(only("+CIEV: 2,3"), "the other telephone rings"); ag_show(&g, PH_CALL_NONE);
    say("AT+BIA=0,0,0,0,0,0,0\r"); out[0] = 0; ag_battery(&g, 2); CHECK(!out[0] && g.battery == 2, "BIA: battery is not reported"); out[0] = 0; ag_show(&g, PH_CALL_INCOMING); CHECK(only("+CIEV: 2,1"), "BIA cannot switch off the call reports"); ag_show(&g, PH_CALL_NONE);
    say("AT+BIA=,,,,1\r"); out[0] = 0; ag_battery(&g, 3); CHECK(only("+CIEV: 5,3"), "BIA with empty places: battery is on again");
    out[0] = 0; ag_codec(&g, true); CHECK(only("+BCS: 2"), "codec offer"); say("AT+BCS=2\r"); CHECK(only("OK") && !strcmp(log_, "7:2 "), "codec accepted"); say("AT+BCS=3\r"); CHECK(only("ERROR") && !log_[0], "wrong codec");
    say("AT+BCC\r"); CHECK(!strcmp(log_, "6: ") && !out[0], "the watch wants the voice"); say("AT+NREC=0\r"); CHECK(only("OK"), "NREC"); say("AT+BVRA=1\r"); CHECK(only("ERROR"), "voice assistant: not here"); say("AT+HUAWEI=1,2\r"); CHECK(only("ERROR"), "unknown command"); say("AT\r"); CHECK(only("OK"), "AT");
    say("AT+CL"); CHECK(!out[0], "half a command"); say("CC\rAT+CO"); CHECK(only("OK"), "the rest, and the start of the next"); say("PS?\r"); CHECK(HAS("+COPS: 0,0,\"TELEPHONE\""), "name of the network");
    say("\r\n\r\n"); CHECK(!out[0], "empty lines"); say("at+chup\r"); CHECK(HAS("ERROR") || HAS("OK"), "small letters do not harm");
    { char big[400]; memset(big, 'A', 399); big[1] = 'T'; big[398] = '\r'; big[399] = 0; say(big); CHECK(only("ERROR"), "a line that is too long"); say("AT+CLCC\r"); CHECK(only("OK"), "after that all is normal"); }
    for (int i = 0; i < 200000; i++) { char r[12]; int n = 1 + (int)(fabsf(rnd()) * 11); const char *a = "AT+=?,0123CHUPBIDVS;\r\r\n"; out[0] = log_[0] = 0; for (int k = 0; k < n; k++) r[k] = a[(int)(fabsf(rnd()) * 23.9f)]; ag_rx(&g, r, n); }
    CHECK(true, "200000 pieces of random text do no harm");
    END("AT commands of a watch");
}
