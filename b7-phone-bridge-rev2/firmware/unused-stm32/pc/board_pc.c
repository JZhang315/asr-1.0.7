/* Simulated board and telephone line. Commands on stdin, one per line; reports on stdout start with "@". */
#include "board.h"
#include "audio.h"
#include "btstack.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static bool hook, led, key, usb = true, pol;
static uint32_t bat = 3900, edges;
static float ring_hz, ring_ph;
static float cad[6], voice_hz, voice_lvl;           /* tone: f1 f2 on off on off (ms); voice: a sine that changes its level like speech */
static double t_line;                               /* s, since the last tone command */
static int16_t *play; static int play_n, play_i;    /* 8 kHz signal for the on-hook receiver: caller number */
static double t_audio;
static float dac8[8000]; static int dac_n;
static int dt_last = -1, dt_same;

void board_hook(bool h) { if (h != hook) printf("@HOOK %d\n", h); hook = h; }
void board_led(bool on) { led = on; }
bool board_key(void) { return key; }
bool board_usb(void) { return usb; }
bool board_polarity(void) { return pol; }
uint32_t board_ring_edges(void) { uint32_t e = edges; edges = 0; return e; }
uint32_t board_battery_mv(void) { return bat; }
void board_audio_trim(float ppm) { (void)ppm; }
void board_alive(void) {}
void board_off(void) { printf("@OFF\n"); fflush(stdout); exit(0); }
void board_reset(void) { printf("@RESET\n"); fflush(stdout); exit(3); }

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

static float gz(const float *s, int n, float f) { float k = 2 * cosf(6.2831853f * f / 8000), a = 0, b = 0; for (int i = 0; i < n; i++) { float t = s[i] + k * a - b; b = a; a = t; } return (a * a + b * b - k * a * b) * 2 / n; }

/* what the telephone exchange hears: dialled digits */
static void listen(const float *s, int n)
{
    static const float hz[8] = {697, 770, 852, 941, 1209, 1336, 1477, 1633}; float g[8], e = 1e-9f; int a = 0, b = 4, k = -1;
    for (int i = 0; i < n; i++) e += s[i] * s[i];
    for (int i = 0; i < 8; i++) g[i] = gz(s, n, hz[i]);
    for (int i = 1; i < 4; i++) if (g[i] > g[a]) a = i;
    for (int i = 5; i < 8; i++) if (g[i] > g[b]) b = i;
    if (e / n > 1e-4f && g[a] + g[b] > .7f * e && g[a] > .1f * e && g[b] > .1f * e) k = a * 4 + b - 4;
    if (k == dt_last) dt_same++; else { dt_last = k; dt_same = 1; }
    if (k >= 0 && dt_same == 2) printf("@DTMF %c\n", "123A456B789C*0#D"[k]);
}

static void block(void)
{
    static uint16_t line[AUDIO_BLOCK], cid[AUDIO_BLOCK], p[AUDIO_BLOCK], n[AUDIO_BLOCK]; static float d8[160]; static int nd;
    for (int i = 0; i < AUDIO_BLOCK; i++, t_line += 1 / 64000.)
    {
        float v = 0.0003f * (rand() / (float)RAND_MAX - .5f), c = v;
        if (cad[2] > 0) { double x = fmod(t_line * 1000, cad[2] + cad[3] + cad[4] + cad[5]); if (x < cad[2] || (cad[4] > 0 && x >= cad[2] + cad[3] && x < cad[2] + cad[3] + cad[4])) v += .1f * sin(6.283185307 * fmod(cad[0] * t_line, 1)) + (cad[1] > 0 ? .1f * sin(6.283185307 * fmod(cad[1] * t_line, 1)) : 0); }
        if (voice_hz > 0) v += voice_lvl * (float)sin(6.283185307 * fmod(voice_hz * t_line, 1)) * (.6f + .4f * (float)sin(6.283185307 * 4 * t_line));
        if (play && play_i / 8 < play_n) c += play[play_i / 8] / 32768.f;
        play_i++;
        line[i] = hook ? (uint16_t)(32768 + 32767 * v) : 32768; cid[i] = hook ? 32768 : (uint16_t)(32768 + 32767 * c);
    }
    if (ring_hz > 0 && !hook) { float o = ring_ph; ring_ph += ring_hz * 2 * .005f; edges += (int)ring_ph - (int)o; if (ring_ph > 1000) ring_ph -= 1000; }
    audio_block(line, cid, 1, p, n, 1);
    for (int i = 0; i < AUDIO_BLOCK; i += 8) { float s = 0; for (int k = 0; k < 8; k++) s += (p[i + k] - n[i + k]) / 4096.f; s /= 8; dac8[dac_n++ % 8000] = s; d8[nd++] = s; }
    if (nd == 160) { listen(d8, 160); nd = 0; }
}

static btstack_timer_source_t tm;
static void on_timer(btstack_timer_source_t *ts)
{
    double t = now(); int k = 0;
    if (t - t_audio > 1) t_audio = t;
    while (t_audio < t && k++ < 40) { block(); t_audio += .005; }
    btstack_run_loop_set_timer(ts, 5); btstack_run_loop_add_timer(ts);
}

static void fsk(const char *num)
{
    static int16_t b[16000]; uint8_t m[64]; int k = 0, n = 0; double ph = 0, fr = 0; uint8_t x = 0;
    m[k++] = 0x80; m[k++] = 0; m[k++] = 1; m[k++] = 8; memcpy(m + k, "12251430", 8); k += 8;
    if (!strcmp(num, "P")) { m[k++] = 4; m[k++] = 1; m[k++] = 'P'; } else { m[k++] = 2; m[k++] = strlen(num); memcpy(m + k, num, strlen(num)); k += strlen(num); }
    m[1] = k - 2; for (int i = 0; i < k; i++) x += m[i]; m[k++] = -x;
    #define BIT(v) for (fr += 8000 / 1200.; fr >= 1; fr--) { ph += 6.283185307 * ((v) ? 1200 : 2200) / 8000; b[n++] = 3000 * sin(ph); }
    for (int i = 0; i < 300; i++) BIT(i & 1)
    for (int i = 0; i < 180; i++) BIT(1)
    for (int i = 0; i < k; i++) { BIT(0) for (int j = 0; j < 8; j++) BIT(m[i] >> j & 1) BIT(1) }
    BIT(1) BIT(1)
    play = b; play_i = 0; play_n = n;
}
static void dtmf(const char *s)
{
    static int16_t b[24000]; int n = 0; const char *keys = "123A456B789C*0#D"; static const float r[] = {697, 770, 852, 941}, c[] = {1209, 1336, 1477, 1633};
    for (; *s; s++) { int k = (int)(strchr(keys, *s) - keys); for (int i = 0; i < 1120; i++) b[n++] = i < 560 ? 2500 * (sin(6.2831853 * r[k >> 2] * i / 8000) + sin(6.2831853 * c[k & 3] * i / 8000)) : 0; }
    play = b; play_i = 0; play_n = n;
}

static void command(char *s)
{
    char a[64] = ""; float f = 0;
    if (sscanf(s, "ring %f", &ring_hz) == 1) return;
    if (sscanf(s, "fsk %63s", a) == 1) { fsk(a); return; }
    if (sscanf(s, "dtmf %63s", a) == 1) { dtmf(a); return; }
    if (!strncmp(s, "tone", 4)) { memset(cad, 0, sizeof cad); sscanf(s, "tone %f %f %f %f %f %f", cad, cad + 1, cad + 2, cad + 3, cad + 4, cad + 5); t_line = 0; return; }
    if (sscanf(s, "voice %f %f", &voice_hz, &voice_lvl) == 2) return;
    if (sscanf(s, "pol %f", &f) == 1) { pol = f > 0; return; }
    if (sscanf(s, "key %f", &f) == 1) { key = f > 0; return; }
    if (sscanf(s, "usb %f", &f) == 1) { usb = f > 0; return; }
    if (sscanf(s, "bat %f", &f) == 1) { bat = (uint32_t)f; return; }
    if (sscanf(s, "dac %f", &f) == 1) { float e = 0; for (int i = 0; i < 8000; i++) e += dac8[i] * dac8[i]; printf("@DAC %.1f %.1f\n", 10 * log10f(gz(dac8, 8000, f) / 4000 + 1e-10f), 10 * log10f(e / 4000 + 1e-10f)); return; }
    if (!strncmp(s, "led", 3)) { printf("@LED %d\n", led); return; }
    if (!strncmp(s, "stats", 5)) { uint32_t u, o; int m; audio_stats(&u, &o, &m); printf("@STATS under %u over %u fill %d\n", (unsigned)u, (unsigned)o, m); return; }
    if (!strncmp(s, "quit", 4)) exit(0);
    printf("@UNKNOWN %s\n", s);
}
static btstack_data_source_t ds;
static void on_stdin(btstack_data_source_t *d, btstack_data_source_callback_type_t t)
{
    static char b[256]; static int n; char c; (void)t;
    if (read(d->source.fd, &c, 1) <= 0) exit(0);
    if (c == '\n') { b[n] = 0; n = 0; command(b); } else if (n < 255) b[n++] = c;
}
void board_pc_start(void)
{
    t_audio = now(); btstack_run_loop_set_timer_handler(&tm, on_timer); btstack_run_loop_set_timer(&tm, 5); btstack_run_loop_add_timer(&tm);
    btstack_run_loop_set_data_source_fd(&ds, 0); btstack_run_loop_set_data_source_handler(&ds, on_stdin); btstack_run_loop_enable_data_source_callbacks(&ds, DATA_SOURCE_CALLBACK_READ); btstack_run_loop_add_data_source(&ds);
}
