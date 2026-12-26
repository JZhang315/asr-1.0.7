/* Caller number tests: gcc -O2 -I../src test_cid.c ../src/cid.c -lm     Usage: test_cid [cases for the statistics] */
#include "cid.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#define P2 6.283185307
static int fails, checks;
#define CHECK(c, ...) do { checks++; int ok_ = (c); printf("%s  ", ok_ ? "ok  " : "FAIL"); printf(__VA_ARGS__); printf("\n"); fails += !ok_; } while (0)
static double gauss(void) { double a = (rand() + 1.0) / (RAND_MAX + 2.0), b = rand() / (double)RAND_MAX; return sqrt(-2 * log(a)) * cos(P2 * b); }

/* line signal in volt -> what the ADC gives. The board weakens the signal by 33 to 35 dB, and mains hum by about 68 dB
   (simulated, see sim/). Input gain +20 dB, 1 V = full scale */
static double line[60 * 8000]; static int N; static int16_t adc[60 * 8000];
typedef struct { double dbv, noise_dbv, hum, baud, shift, twist; int v23; } sig_t;      /* hum: volt at 50 Hz between USB and line */
static double wgt(double f) { return 0.021 * 10 / sqrt(1 + pow(430 / f, 2)); }
static double hum(double f) { return pow(10, -68 / 20.0) * 10 / (1 + pow(190 / f, 2.4)); }
static void silence(int ms) { for (int i = 0; i < ms * 8; i++) line[N++] = 0; }
static double ph, tacc;
static void fbit(const sig_t *s, int b)
{
    double f = (s->v23 ? (b ? 1300 : 2100) : (b ? 1200 : 2200)) + s->shift, a = pow(10, s->dbv / 20) * sqrt(2) * pow(10, (b ? s->twist : -s->twist) / 40);
    tacc += 8000 / s->baud;
    while (tacc >= 1) { line[N++] = a * wgt(f) * sin(ph); ph = fmod(ph + P2 * f / 8000, P2); tacc -= 1; }
}
static void fbyte(const sig_t *s, int v) { fbit(s, 0); for (int i = 0; i < 8; i++) fbit(s, v >> i & 1); fbit(s, 1); }
static void fsk(const sig_t *s, const uint8_t *m, int n, int seize, int mark, int bad)
{
    uint8_t c = 0;
    for (int i = 0; i < seize; i++) fbit(s, i & 1);
    for (int i = 0; i < mark; i++) fbit(s, 1);
    for (int i = 0; i < n; i++) { c += m[i]; fbyte(s, m[i]); if (rand() % 3 == 0) fbit(s, 1); } fbyte(s, (uint8_t)(-c + bad)); fbit(s, 1); fbit(s, 1);
}
static int mdmf(uint8_t *m, const char *num, const char *name)
{
    int n = 2; m[0] = 0x80; m[n++] = 1; m[n++] = 8; memcpy(m + n, "12251630", 8); n += 8; if (num) { m[n++] = 2; m[n++] = strlen(num); memcpy(m + n, num, strlen(num)); n += strlen(num); } else { m[n++] = 4; m[n++] = 1; m[n++] = 'P'; }
    if (name) { m[n++] = 7; m[n++] = strlen(name); memcpy(m + n, name, strlen(name)); n += strlen(name); } m[1] = n - 2; return n;
}
static int sdmf(uint8_t *m, const char *num) { int n = 10 + strlen(num); m[0] = 4; m[1] = n - 2; memcpy(m + 2, "12251630", 8); memcpy(m + 10, num, strlen(num)); return n; }
static void dtmf(const sig_t *s, const char *d, int on, int off)
{
    const char *k = "123A456B789C*0#D"; const double r[] = {697, 770, 852, 941}, c[] = {1209, 1336, 1477, 1633};
    for (; *d; d++) { int i = strchr(k, *d) - k; double f1 = r[i >> 2] * (1 + s->shift / 1700), f2 = c[i & 3] * (1 + s->shift / 1700), a = pow(10, s->dbv / 20) * sqrt(2);
        for (int t = 0; t < on * 8; t++) line[N++] = a * (wgt(f1) * sin(P2 * f1 * t / 8000) + pow(10, s->twist / 20) * wgt(f2) * sin(P2 * f2 * t / 8000));
        silence(off); }
}
static void ringing(int ms) { for (int i = 0; i < ms * 8; i++, N++) line[N] = 127 * 0.00022 * 10 * sin(P2 * 25 * i / 8000.0) + 0.02 * sin(P2 * 175 * i / 8000.0); }
static void make_adc(const sig_t *s)
{
    for (int i = 0; i < N; i++) { double h = 0; if (s->hum) for (int k = 1; k < 27; k += 2) h += s->hum * sqrt(2) / (k == 1 ? 1 : k < 8 ? 30 : k < 20 ? 150 : 300) * hum(50 * k) * sin(P2 * 50 * k * i / 8000.0 + k);
        double v = (line[i] + h + pow(10, s->noise_dbv / 20) * 0.21 * gauss()) * 32768; adc[i] = v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)lrint(v); }
}
static cid_t C;
static void go(const sig_t *s) { make_adc(s); for (int i = 0; i < N; i += 80) cid_feed(&C, adc + i, N - i < 80 ? N - i : 80); }
static void begin(void) { N = 0; ph = tacc = 0; cid_init(&C); }
static const sig_t S0 = {-20, -60, 0, 1200, 0, 0, 0};

int main(int argc, char **argv)
{
    uint8_t m[96]; int n; sig_t s = S0; const char *num = "13800138000";
    begin(); ringing(1000); silence(500); n = mdmf(m, num, 0); fsk(&s, m, n, 300, 180, 0); silence(500); go(&s); CHECK(C.res == CID_NUMBER && !strcmp(C.num, num), "FSK Bell 202, multiple format, after the first ring: %s", C.num);
    s.v23 = 1; begin(); silence(300); n = mdmf(m, "02079460000", "J SMITH"); fsk(&s, m, n, 300, 80, 0); silence(300); go(&s); CHECK(!strcmp(C.num, "02079460000"), "FSK V.23 with name, short mark tone, before the first ring: %s", C.num);
    s = S0; begin(); silence(300); n = sdmf(m, "5551234567"); fsk(&s, m, n, 300, 180, 0); silence(300); go(&s); CHECK(!strcmp(C.num, "5551234567"), "FSK single format: %s", C.num);
    begin(); silence(300); n = mdmf(m, 0, 0); fsk(&s, m, n, 300, 180, 0); silence(300); go(&s); CHECK(C.res == CID_HIDDEN && !C.num[0], "FSK: number is hidden by the caller");
    begin(); silence(300); n = mdmf(m, num, 0); fsk(&s, m, n, 300, 180, 1); silence(300); go(&s); CHECK(C.res == CID_NONE, "FSK: wrong checksum -> no number instead of a wrong one");
    s.dbv = -38; s.noise_dbv = -58; s.hum = 10; begin(); silence(300); n = mdmf(m, num, 0); fsk(&s, m, n, 300, 180, 0); silence(300); go(&s); CHECK(!strcmp(C.num, num), "FSK very weak (-38 dBV) with noise and 10 V mains hum: %s", C.num);
    s = S0; s.baud = 1212; s.shift = 20; s.twist = 6; begin(); silence(300); n = mdmf(m, num, 0); fsk(&s, m, n, 300, 180, 0); silence(300); go(&s); CHECK(!strcmp(C.num, num), "FSK 1 %% too fast, tones 20 Hz off, 6 dB difference: %s", C.num);
    s = S0; begin(); silence(300); dtmf(&s, "D13800138000C", 50, 50); silence(500); go(&s); CHECK(!strcmp(C.num, num), "DTMF D...C, 50 ms: %s", C.num);
    begin(); silence(300); dtmf(&s, "A0701112233#", 70, 70); silence(500); go(&s); CHECK(!strcmp(C.num, "0701112233"), "DTMF A...#, 70 ms, same digits in a row: %s", C.num);
    begin(); silence(300); dtmf(&s, "13800138000", 50, 50); silence(500); go(&s); CHECK(!strcmp(C.num, num), "DTMF without start and end mark: %s", C.num);
    begin(); silence(300); dtmf(&s, "B10C", 70, 70); silence(500); go(&s); CHECK(C.res == CID_HIDDEN, "DTMF information code: number hidden");
    s.dbv = -34; s.noise_dbv = -56; s.hum = 60; s.twist = 4; begin(); silence(300); dtmf(&s, "D13800138000C", 50, 50); silence(500); go(&s); CHECK(!strcmp(C.num, num), "DTMF weak (-34 dBV) with noise and hum: %s", C.num);
    s = S0; begin(); silence(200); dtmf(&s, "12", 70, 70); silence(500); go(&s); CHECK(C.res == CID_NONE, "two tones are not a number");
    {
        begin(); int wrong = 0; s = S0; s.noise_dbv = -35;               /* conversation on the wired telephone and noise */
        for (int r = 0; r < 10; r++) { N = 0; double a = 0, p = 0; for (int i = 0; i < 60 * 8000; i++) { double hz = 120 + 60 * sin(i * 0.0007) + 30 * sin(i * 0.00031), e = 0.5 + 0.5 * sin(i * 0.0026 + 1.3 * sin(i * 0.0005)); p += P2 * hz / 8000; a = 0.9 * a + 0.1 * gauss(); double v = 0; for (int k = 1; k < 24; k++) v += sin(k * p) / k * (1 + 3 * exp(-pow((hz * k - 700 - 500 * sin(i * 0.0004)) / 200, 2))); line[N++] = 0.05 * e * e * (v + 2 * a); } go(&s); wrong += C.res != CID_NONE; cid_clear(&C); }
        CHECK(!wrong, "10 minutes of speech and noise: no false number");
    }
    int T = argc > 1 ? atoi(argv[1]) : 200;                              /* statistics: random numbers, levels, noise, hum, tolerances */
    for (int kind = 0; kind < 3; kind++) for (int lev = 0; lev < 3; lev++)
    {
        static const double L[] = {-26, -32, -38}, H[] = {60, 30, 10}; int ok = 0, bad = 0;
        for (int k = 0; k < T; k++)
        {
            srand(k * 7 + 1); char x[20]; int len = 7 + rand() % 9; for (int i = 0; i < len; i++) x[i] = '0' + rand() % 10; x[len] = 0;
            s = S0; s.dbv = L[lev]; s.noise_dbv = L[lev] - 20 - rand() % 10; s.hum = rand() % (int)H[lev]; s.baud = 1200 * (1 + (rand() % 21 - 10) / 1000.0); s.shift = rand() % 41 - 20; s.twist = rand() % 9 - 4; s.v23 = kind == 1;
            begin(); silence(100 + rand() % 50); if (kind < 2) { n = rand() & 1 ? mdmf(m, x, 0) : sdmf(m, x); fsk(&s, m, n, 300, kind ? 60 + rand() % 40 : 155 + rand() % 50, 0); } else { char y[24]; snprintf(y, sizeof y, "%c%sC", rand() & 1 ? 'A' : 'D', x); dtmf(&s, y, 50 + rand() % 30, 50 + rand() % 30); } silence(400); go(&s);
            if (!strcmp(C.num, x)) ok++; else if (C.res == CID_NUMBER) bad++;
        }
        CHECK(ok >= T * (lev < 2 ? 0.99 : 0.95) && !bad, "%s at %.0f dBV, mains hum up to %.0f V: %d of %d numbers right, %d wrong numbers", kind == 0 ? "FSK Bell 202" : kind == 1 ? "FSK V.23" : "DTMF", L[lev], H[lev], ok, T, bad);
    }
    printf("\n%d checks, %d failed\n", checks, fails); return fails != 0;
}
