/* Five simulated watches and a simulated telephone line around the real bt.c, main.c, ag.c and bridge.c. */
#include "sdk_pc.h"
#include "../../src/chip/chip.h"
#include "../../src/voice.h"
#include "../unit/t.h"

#define NW 5
#define MS 10
volatile uint32_t g_hook_mic, g_hook_spk, g_rec;
const wiced_bt_cfg_settings_t bt_cfg;
const wiced_bt_cfg_buf_pool_t bt_pools[1];
const wiced_bt_audio_config_buffer_t bt_audio_buffers;
const uint8_t bt_sdp[4];
const uint16_t bt_sdp_size = 4;
static uint32_t now;

/* ---------------------------------------------------------------- jobs for later */
typedef struct { uint32_t t; void (*f)(int, int); int a, b; } job_t;
static job_t J[400];
static int nj;
static void later(int ms, void (*f)(int, int), int a, int b)
{
    if (nj >= 400) { printf("FAIL  job list full\n"); exit(1); }
    J[nj++] = (job_t){now + ms, f, a, b};
}
static void jobs(void)
{
    for (int i = 0; i < nj; i++) if ((int32_t)(now - J[i].t) >= 0)
    {
        job_t j = J[i];
        J[i] = J[--nj];
        i = -1;
        j.f(j.a, j.b);
    }
}

/* ---------------------------------------------------------------- watches */
typedef struct
{
    bool here, pairing, linked, slc, bonded, msbc, no_bcs;
    int h, rings, call, setup, step, nrx, ok, err;
    char clip[32], rx[600];
} ww_t;
typedef struct { bool used, server, open; int w; wiced_bt_port_mgmt_cback_t *cb; wiced_bt_rfcomm_data_cback_t *data; } ch_t;
static ww_t W[NW];
static ch_t C[64];
static int nch = 1, max_links, bad;
static wiced_result_t (*ev_cb)(wiced_bt_management_evt_t, wiced_bt_management_evt_data_t *);

static void addr(int w, uint8_t *a) { memset(a, 0x10 + w, 6); }
static int who(const uint8_t *a) { return a[0] - 0x10; }
static int links(void) { int n = 0; for (int i = 0; i < NW; i++) n += W[i].linked; return n; }
static void bug(const char *s) { printf("   wrong use of the library at %u ms: %s\n", now, s); bad++; }

static void w_cmd(int w, const char *s)
{
    char b[80];
    if (!W[w].linked || !C[W[w].h].data) return;
    snprintf(b, sizeof(b), "%s\r", s);
    int k = strlen(b) / 2;                                  /* in two pieces, like on the air */
    C[W[w].h].data(W[w].h, b, k);
    if (W[w].linked) C[W[w].h].data(W[w].h, b + k, strlen(b) - k);
}
static void w_seq(int w, int id)
{
    static const char *seq[] = {"AT+BRSF=700", "AT+BAC=1,2", "AT+BAC=1", "AT+CIND=?", "AT+CIND?", "AT+CMER=3,0,0,1", "AT+CLIP=1", "AT+CCWA=1"};
    w_cmd(w, seq[id]);
}
static void w_bcs(int w, int codec) { char b[20]; snprintf(b, 20, "AT+BCS=%d", codec); w_cmd(w, b); }

static void w_line(int w, char *s)
{
    int a, b;
    if (!strcmp(s, "OK"))
    {
        W[w].ok++;
        if (W[w].step == 0) { W[w].step = 3; later(20, w_seq, w, W[w].msbc ? 1 : 2); }
        else if (W[w].step < 8) later(20, w_seq, w, W[w].step++);
    }
    else if (!strcmp(s, "ERROR")) W[w].err++;
    else if (!strcmp(s, "RING")) W[w].rings++;
    else if (sscanf(s, "+CLIP: \"%31[^\"]\"", W[w].clip) == 1) {}
    else if (sscanf(s, "+CIEV: %d,%d", &a, &b) == 2) { if (a == 1) W[w].call = b; if (a == 2) W[w].setup = b; }
    else if (sscanf(s, "+BCS: %d", &a) == 1) { if (!W[w].no_bcs) later(30, w_bcs, w, a); }
    else if (!strncmp(s, "+CIND: (", 8)) W[w].slc = true;
}

static void link_up(int w, int h)
{
    W[w].linked = true;
    W[w].h = h;
    W[w].step = W[w].nrx = W[w].call = W[w].setup = 0;
    W[w].slc = false;
    C[h].open = true;
    C[h].w = w;
    if (links() > max_links) max_links = links();
    if (!W[w].bonded)
    {
        wiced_bt_management_evt_data_t d;
        memset(&d, 0, sizeof(d));
        addr(w, d.paired_device_link_keys_update.bd_addr);
        d.paired_device_link_keys_update.key_data.br_edr_key[0] = w;
        ev_cb(BTM_PAIRED_DEVICE_LINK_KEYS_UPDATE_EVT, &d);
        W[w].bonded = true;
        W[w].pairing = false;
    }
    C[h].cb(WICED_BT_RFCOMM_SUCCESS, h);
    if (W[w].linked) later(50, w_seq, w, 0);
}
static void link_down(int h, int unused)
{
    int w = C[h].w;
    if (!C[h].used || !C[h].open) return;
    C[h].open = false;
    if (w >= 0) W[w].linked = false;
    C[h].cb(WICED_BT_RFCOMM_CLOSED, h);
}
static bool will_talk(int w) { return W[w].here && !W[w].linked && (W[w].bonded || W[w].pairing); }
static void page_done(int h, int w)
{
    if (!C[h].used || C[h].server || C[h].w != w) return;
    if (will_talk(w)) link_up(w, h); else C[h].cb(WICED_BT_RFCOMM_CLOSED, h);
}
static void w_connect(int w, int unused)                    /* the watch itself connects to the board */
{
    if (W[w].linked || !W[w].here) return;
    for (int h = 1; h < nch; h++) if (C[h].used && C[h].server && !C[h].open) { link_up(w, h); return; }
}
static void gone(int w);

/* ---------------------------------------------------------------- library functions */
int wiced_bt_rfcomm_create_connection(uint16_t uuid, uint8_t scn, int server, uint16_t mtu, uint8_t *a, uint16_t *h, wiced_bt_port_mgmt_cback_t *cb)
{
    int k = 0, i;
    for (i = 1; i < nch; i++) k += C[i].used;
    if (k >= 7) { bug("more than 7 RFCOMM ports"); return 5; }
    if (nch < 64) i = nch++; else for (i = 1; i < 63 && C[i].used; i++) {}
    if (!server && !scn) bug("channel 0");
    C[i] = (ch_t){true, server, false, server ? -1 : who(a), cb, NULL};
    *h = i;
    if (!server) later(will_talk(who(a)) ? 700 : 5000, page_done, i, who(a));
    return 0;
}
int wiced_bt_rfcomm_remove_connection(uint16_t h, int all)
{
    if (h == 0 || h >= 64 || !C[h].used) { bug("close of an unknown port"); return 1; }
    if (C[h].open) link_down(h, 0);
    if (all || !C[h].server) C[h].used = false;
    return 0;
}
int wiced_bt_rfcomm_check_connection(uint16_t h, uint8_t *a, uint16_t *cid) { *cid = 1; addr(C[h].w, a); return 0; }
int wiced_bt_rfcomm_set_data_callback(uint16_t h, wiced_bt_rfcomm_data_cback_t *cb) { C[h].data = cb; return 0; }
int wiced_bt_rfcomm_write_data(uint16_t h, char *p, uint16_t n, uint16_t *done)
{
    int w = C[h].w;
    *done = n;
    if (!C[h].open || w < 0) { bug("write to a closed port"); return 1; }
    for (int i = 0; i < n; i++)
    {
        if (p[i] != '\r' && p[i] != '\n') { if (W[w].nrx < 599) W[w].rx[W[w].nrx++] = p[i]; continue; }
        if (!W[w].nrx) continue;
        W[w].rx[W[w].nrx] = 0;
        W[w].nrx = 0;
        w_line(w, W[w].rx);
    }
    return 0;
}

static uint8_t nv[0x400][64];
static int nvn[0x400];
uint16_t wiced_hal_write_nvram(uint16_t id, uint16_t n, uint8_t *p, int *r) { if (n > 64) bug("flash record too long"); memcpy(nv[id], p, n); nvn[id] = n; *r = 0; return n; }
uint16_t wiced_hal_read_nvram(uint16_t id, uint16_t n, uint8_t *p, int *r) { if (!nvn[id]) { *r = 1; return 0; } memcpy(p, nv[id], n); *r = 0; return nvn[id]; }
void wiced_hal_delete_nvram(uint16_t id, int *r) { nvn[id] = 0; *r = 0; }
static int bufs;
void *wiced_bt_get_buffer(uint16_t n) { bufs++; return malloc(n); }
void wiced_bt_free_buffer(void *p) { bufs--; free(p); }

static void (*sdp_cb)(uint16_t);
static bool sdp_ok;
static void sdp_done(int ok, int b) { sdp_ok = ok; sdp_cb(ok ? 0 : 1); }
void wiced_bt_sdp_db_init(uint8_t *p, uint16_t n) {}
void wiced_bt_sdp_init_discovery_db(wiced_bt_sdp_discovery_db_t *d, uint32_t n, int nu, wiced_bt_uuid_t *u, int na, uint16_t *a) {}
int wiced_bt_sdp_service_search_attribute_request(uint8_t *a, wiced_bt_sdp_discovery_db_t *db, void (*cb)(uint16_t))
{
    bool ok = will_talk(who(a));
    sdp_cb = cb;
    later(ok ? 400 : 5120, sdp_done, ok, 0);
    return 1;
}
wiced_bt_sdp_discovery_record_t *wiced_bt_sdp_find_service_uuid_in_db(wiced_bt_sdp_discovery_db_t *db, wiced_bt_uuid_t *u, wiced_bt_sdp_discovery_record_t *s) { static wiced_bt_sdp_discovery_record_t r; return sdp_ok ? &r : NULL; }
int wiced_bt_sdp_find_protocol_list_elem_in_rec(wiced_bt_sdp_discovery_record_t *r, uint16_t id, wiced_bt_sdp_protocol_elem_t *e) { e->num_params = 1; e->params[0] = 3; return 1; }

static bool pairable, sniff[NW];
static int roles;
void wiced_bt_set_pairable_mode(uint8_t a, uint8_t b) { pairable = a; }
int wiced_bt_dev_set_connectability(uint8_t m, uint16_t w, uint16_t i) { return 0; }
int wiced_bt_dev_set_discoverability(uint8_t m, uint16_t w, uint16_t i) { return 0; }
int wiced_bt_dev_set_link_policy(uint8_t *a, uint16_t *p) { return 0; }
int wiced_bt_dev_switch_role(uint8_t *a, uint8_t r, void *cb) { roles++; return 0; }
uint8_t wiced_bt_l2cap_set_desire_role(uint8_t r) { return r; }
static void sniff_ev(int w, int on)
{
    wiced_bt_management_evt_data_t d;
    static uint8_t a[6];
    if (!W[w].linked) return;
    addr(w, a);
    d.power_mgmt_notification.bd_addr = a;
    d.power_mgmt_notification.status = on ? WICED_POWER_STATE_SNIFF : 0;
    sniff[w] = on;
    ev_cb(BTM_POWER_MANAGEMENT_STATUS_EVT, &d);
}
int wiced_bt_dev_set_sniff_mode(uint8_t *a, uint16_t mn, uint16_t mx, uint16_t at, uint16_t to) { later(50, sniff_ev, who(a), 1); return WICED_BT_PENDING; }
int wiced_bt_dev_cancel_sniff_mode(uint8_t *a) { later(50, sniff_ev, who(a), 0); return WICED_BT_PENDING; }
int wiced_bt_dev_delete_bonded_device(uint8_t *a) { return 0; }

static void (*inq_cb)(wiced_bt_dev_inquiry_scan_result_t *, uint8_t *);
static bool inq;
static void inq_done(int a, int b)
{
    if (!inq) return;
    for (int w = 0; w < NW; w++) if (W[w].here && W[w].pairing)
    {
        wiced_bt_dev_inquiry_scan_result_t r = {.dev_class = {0x24, 0x04, 0x04}, .rssi = -50 - w};
        uint8_t eir[240] = {0};
        const char *n = "HUAWEI TalkBand B7";
        addr(w, r.remote_bd_addr);
        eir[0] = strlen(n) + 1;
        eir[1] = 9;
        memcpy(eir + 2, n, strlen(n));
        inq_cb(&r, eir);
    }
    inq = false;
    inq_cb(NULL, NULL);
}
int wiced_bt_start_inquiry(wiced_bt_dev_inq_parms_t *q, void (*cb)(wiced_bt_dev_inquiry_scan_result_t *, uint8_t *))
{
    if (inq) bug("second search");
    inq = true;
    inq_cb = cb;
    later(q->duration * 1280, inq_done, 0, 0);
    return WICED_BT_PENDING;
}
int wiced_bt_cancel_inquiry(void) { inq = false; return 0; }

/* voice link */
static int sco = -1, sco_w = -1, sco_wbs, sco_fail, sco_mask, sco_idx, rate;
static bool audio_ready;
static void sco_up(int idx, int w)
{
    wiced_bt_management_evt_data_t d;
    if (idx != sco) return;
    if (sco_fail > 0 || !W[w].linked)
    {
        if (sco_fail > 0) sco_fail--;
        sco = -1;
        d.sco_disconnected.sco_index = idx;
        ev_cb(BTM_SCO_DISCONNECTED_EVT, &d);
        return;
    }
    sco_w = w;
    d.sco_connected.sco_index = idx;
    ev_cb(BTM_SCO_CONNECTED_EVT, &d);
}
int wiced_bt_sco_create_as_initiator(uint8_t *a, uint16_t *idx, wiced_bt_sco_params_t *p)
{
    if (sco >= 0) { bug("second voice link"); return WICED_BT_ERROR; }
    if (!audio_ready) bug("voice link without audio_sco(true)");
    if (!W[who(a)].linked) bug("voice link to a watch that is not connected");
    if ((rate == 16000) != !!p->use_wbs) bug("sample rate");
    sco = *idx = ++sco_idx;
    sco_wbs = p->use_wbs;
    sco_mask = p->packet_types;
    later(150, sco_up, sco, who(a));
    return WICED_BT_PENDING;
}
static void sco_down(int idx, int b)
{
    wiced_bt_management_evt_data_t d;
    if (idx != sco || sco < 0) return;
    sco = sco_w = -1;
    d.sco_disconnected.sco_index = idx;
    ev_cb(BTM_SCO_DISCONNECTED_EVT, &d);
}
int wiced_bt_sco_remove(uint16_t idx)
{
    if ((int)idx != sco) { bug("close of an unknown voice link"); return WICED_BT_ERROR; }
    later(80, sco_down, idx, 0);
    return WICED_BT_PENDING;
}
void wiced_bt_sco_accept_connection(uint16_t i, uint8_t st, wiced_bt_sco_params_t *p) {}
void wiced_bt_dev_confirm_req_reply(int r, uint8_t *a) {}
void wiced_bt_dev_pin_code_reply(uint8_t *a, int r, uint8_t n, uint8_t *p) {}
int wiced_bt_stack_init(wiced_result_t (*cb)(wiced_bt_management_evt_t, wiced_bt_management_evt_data_t *), const wiced_bt_cfg_settings_t *c, const wiced_bt_cfg_buf_pool_t *p)
{
    wiced_bt_management_evt_data_t d;
    ev_cb = cb;
    memset(&d, 0, sizeof(d));
    cb(BTM_ENABLED_EVT, &d);
    return 0;
}
static wiced_timer_t *tmr;
void wiced_init_timer(wiced_timer_t *t, void (*cb)(uint32_t), uint32_t a, int k) { t->cb = cb; t->arg = a; }
void wiced_start_timer(wiced_timer_t *t, uint32_t ms) { tmr = t; }

/* a watch goes out of range */
static void gone(int w)
{
    int h = W[w].h;
    W[w].here = false;
    if (!W[w].linked) return;
    if (sco_w == w) sco_down(sco, 0);
    link_down(h, 0);
}

/* ---------------------------------------------------------------- board and telephone line */
static bool hook, key, ringing, off;
static int edges_ms, nheard;
static bridge_saved_t bsaved;
static char heard[40];
void board_init(void) {}
void board_hook(bool h) { hook = h; }
void board_led(bool on) {}
void board_off(void) { off = true; bt_down(); }
void board_flash_mode(void) {}
void board_load(bridge_saved_t *s) { *s = bsaved; }
void board_save(const bridge_saved_t *s) { bsaved = *s; }
void board_read(bridge_in_t *in)
{
    memset(in, 0, sizeof(*in));
    in->key = key;
    in->usb = true;
    in->battery_mv = 4000;
    if (ringing && now % 5000 < 1000 && (edges_ms += MS) >= 20) { edges_ms = 0; in->ring_edges = 1; }
}
void audio_init(void) {}
void audio_tick(void) {}
void audio_rate(int hz) { rate = hz; }
void audio_sco(bool on) { if (!on && sco >= 0 && sco_w >= 0) bug("audio_sco(false) while the voice link is open"); audio_ready = on; }

static int digit(const int16_t *x, int n)
{
    static const float fr[8] = {697, 770, 852, 941, 1209, 1336, 1477, 1633};
    float e[8];
    int r = 0, c = 4;
    for (int k = 0; k < 8; k++)
    {
        float a = 0, b = 0;
        for (int i = 0; i < n; i++) { float p = 6.2831853f * fr[k] * i / 8000; a += x[i] * cosf(p); b += x[i] * sinf(p); }
        e[k] = (a * a + b * b) / n / n;
    }
    for (int k = 1; k < 4; k++) { if (e[k] > e[r]) r = k; if (e[4 + k] > e[c]) c = 4 + k; }
    return e[r] > 1e5f && e[c] > 1e5f ? "123A456B789C*0#D"[r * 4 + c - 4] : 0;
}
static void line_audio(void)                                /* dial tone after going off-hook; notes the digits that the board sends */
{
    static int16_t buf[160];
    static int nb, last;
    static float ph;
    static uint32_t hook_ms;
    int r = rate == 16000 ? 2 : 1, n = 80 * r;
    int16_t t[160] = {0}, in[160], out[160];
    hook_ms = hook ? hook_ms + MS : 0;
    if (!hook || sco_w < 0) { nb = last = 0; return; }
    voice_to_line(t, n, rate);
    for (int i = 0; i < 80; i++) buf[nb++] = t[i * r];
    if (nb == 160)
    {
        int d = digit(buf, 160);
        if (d && d != last && nheard < 39) { heard[nheard++] = d; heard[nheard] = 0; }
        last = d;
        nb = 0;
    }
    for (int i = 0; i < n; i++)
    {
        ph = fmodf(ph + 6.2831853f * 450 / (8000 * r), 6.2831853f);
        in[i] = hook_ms < 1800 && !nheard ? 3000 * sinf(ph) : rnd() * 20;
    }
    voice_from_line(in, t, out, n, rate);
}
static void run(int ms) { for (int i = 0; i < ms; i += MS) { now += MS; jobs(); if (tmr) tmr->cb(tmr->arg); line_audio(); } }
static void cid_dtmf(const char *s)                         /* caller number with DTMF, before the first ring */
{
    static const float R[4] = {697, 770, 852, 941}, K[4] = {1209, 1336, 1477, 1633};
    int16_t b[80];
    int t = 0;
    for (; *s; s++)
    {
        const char *keys = "123A456B789C*0#D";
        int k = strchr(keys, *s) - keys;
        for (int f = 0; f < 14; f++)
        {
            for (int i = 0; i < 80; i++, t++) b[i] = f < 7 ? 2500 * (sinf(6.2831853f * R[k / 4] * t / 8000) + sinf(6.2831853f * K[k % 4] * t / 8000)) : 0;
            voice_on_hook(b, 80);
        }
    }
    memset(b, 0, sizeof(b));
    for (int i = 0; i < 40; i++) voice_on_hook(b, 80);
}
static void hold(int ms) { key = true; run(ms); key = false; run(200); }
static bool all(int n) { int k = 0; for (int w = 0; w < NW; w++) k += W[w].linked && W[w].slc; return k == n; }
extern void application_start(void);

int main(int argc, char **argv)
{
    int part = argc > 1 ? atoi(argv[1]) : 0, r = 0;
    if (argc > 2) seed = atoi(argv[2]);
    for (int w = 0; w < NW; w++) W[w].msbc = true;
    W[3].msbc = false;                                      /* an older headset */
    if (part) for (int w = 0; w < 4; w++)                   /* parts 1..3: four watches are saved already */
    {
        struct { uint8_t used, scn, kt, has, a[6], key[16]; } s = {1, 0, 4, 1, {0}, {0}};
        addr(w, s.a);
        wiced_hal_write_nvram(0x220 + w, sizeof(s), (uint8_t *)&s, &r);
        W[w].bonded = W[w].here = true;
    }
    application_start();
    if (part == 0)
    {
        run(1000);
        for (int w = 0; w < 4; w++)
        {
            W[w].here = W[w].pairing = true;
            if (w) hold(3500);
            run(20000);
            CHECK(W[w].linked && W[w].slc && all(w + 1), "watch %d is found, paired and connected; %d connected", w + 1, links());
        }
        CHECK(!pairable, "after pairing no other device can pair");
        CHECK(roles >= 4, "the board asks to give the clock on every link");
        run(10000);
        CHECK(sniff[0] && sniff[1] && sniff[2] && sniff[3], "without calls all links rest");
        CHECK(nvn[0x220] && nvn[0x221] && nvn[0x222] && nvn[0x223], "4 watches are saved in flash");
        W[4].here = W[4].pairing = true;
        hold(3500);
        run(25000);
        CHECK(W[4].linked && links() == 4, "a fifth watch takes one place: %d connected", links());
        run(30000);
        CHECK(links() == 4, "the replaced watch stays away (%d)", links());
    }
    if (part == 1)
    {
        run(15000);
        CHECK(all(4), "after switching on: all 4 watches connected within 15 s (%d)", links());
        cid_dtmf("D13812345678C");
        ringing = true;
        run(5500);
        for (int w = 0; w < 4; w++) r += W[w].rings > 0 && W[w].setup == 1;
        CHECK(r == 4, "all 4 watches ring (%d)", r);
        r = 0;
        for (int w = 0; w < 4; w++) r += !strcmp(W[w].clip, "13812345678");
        CHECK(r == 4, "all 4 watches show the number %s (%d)", W[0].clip, r);
        w_cmd(0, "AT+CHUP");
        run(200);
        CHECK(W[0].setup == 0 && !hook && W[1].setup == 1, "watch 1 rejects: only watch 1 stops ringing");
        w_cmd(2, "ATA");
        ringing = false;
        run(1500);
        CHECK(hook, "watch 3 answers: the line is taken");
        CHECK(W[2].call == 1 && W[2].setup == 0, "watch 3 shows the call");
        CHECK(!W[1].setup && !W[3].setup && !W[1].call && !W[3].call, "the other watches stop ringing");
        CHECK(sco_w == 2 && sco_wbs, "the voice link goes to watch 3, wide voice");
        int e = W[1].err;
        w_cmd(1, "AT+BCC");
        w_cmd(1, "ATA");
        run(300);
        CHECK(sco_w == 2 && W[1].err == e + 2, "another watch cannot get the voice");
        run(3000);
        w_cmd(1, "AT+CHUP");
        run(300);
        CHECK(hook, "another watch cannot end the call");
        w_cmd(2, "AT+CHUP");
        run(1500);
        CHECK(!hook && sco < 0 && W[2].call == 0, "watch 3 hangs up: line free, voice link closed");
        int c0 = W[1].rings;
        ringing = true;
        run(5500);
        CHECK(W[1].rings > c0 && W[0].setup == 1, "the next call rings on all watches again");
        gone(1);
        w_cmd(3, "ATA");
        ringing = false;
        run(1500);
        CHECK(hook && sco_w == 3 && !sco_wbs, "a watch without wide voice gets normal voice");
        gone(3);
        run(16000);
        CHECK(!hook, "the watch with the call is gone: the line is released");
        W[1].here = W[3].here = true;
        run(75000);
        CHECK(all(4), "watches that come back are connected again (%d)", links());
    }
    if (part == 2)
    {
        run(15000);
        int e = W[0].ok;
        w_cmd(0, "ATD0123456789;");
        run(8000);
        CHECK(W[0].ok > e && hook, "dial from watch 1: OK, line taken");
        CHECK(sco_w == 0, "voice link to watch 1");
        CHECK(!strcmp(heard, "0123456789"), "the line hears the number: %s", heard);
        CHECK(W[0].setup == 2 && W[1].setup == 0, "only watch 1 shows the outgoing call");
        w_cmd(0, "AT+CHUP");
        run(2000);
        CHECK(!hook && sco < 0, "end of the call");
        nheard = 0;
        w_cmd(1, "AT+BLDN");
        run(8000);
        CHECK(hook && sco_w == 1 && !strcmp(heard, "0123456789"), "redial from another watch: %s", heard);
        nheard = 0;
        w_cmd(1, "AT+VTS=5");
        run(700);
        w_cmd(1, "AT+VTS=#");
        run(700);
        CHECK(!strcmp(heard, "5#"), "number keys during the call: %s", heard);
        w_cmd(1, "AT+CHUP");
        run(2000);
        e = W[2].err;
        w_cmd(2, "ATD>1;");
        run(200);
        CHECK(W[2].err == e + 1 && !hook, "memory dialling is refused");
        W[2].no_bcs = true;
        w_cmd(2, "ATD12;");
        run(9000);
        CHECK(sco_w == 2 && !sco_wbs && hook, "a watch that does not answer about the codec gets normal voice after 3 s");
        w_cmd(2, "AT+CHUP");
        run(2000);
        sco_fail = 2;
        w_cmd(0, "ATD12;");
        run(5000);
        CHECK(sco_w == 0 && !sco_wbs && sco_mask == 7, "two failed voice links: the third attempt uses the oldest kind and works");
        w_cmd(0, "AT+CHUP");
        run(2000);
        CHECK(!hook && sco < 0, "end of the call");
    }
    if (part == 3)                                          /* disorder: watches come and go, commands at the same time */
    {
        int worst = 0;
        for (int round = 0; round < 60; round++)
        {
            for (int w = 0; w < 4; w++) switch ((int)(fabsf(rnd()) * 10))
            {
                case 0: gone(w); break;
                case 1: W[w].here = true; later(400, w_connect, w, 0); break;
                case 2: w_cmd(w, "ATA"); break;
                case 3: w_cmd(w, "AT+CHUP"); break;
                case 4: w_cmd(w, "ATD123;"); break;
                case 5: w_cmd(w, "AT+BCC"); break;
                case 6: w_cmd(w, "AT+BLDN"); break;
            }
            ringing = rnd() > 0.2f;
            run(200 + (int)(fabsf(rnd()) * 4000));
            r = 0;
            for (int w = 0; w < 4; w++) r += W[w].call;
            if (r > worst) worst = r;
        }
        ringing = false;
        for (int w = 0; w < 4; w++) { W[w].here = true; w_cmd(w, "AT+CHUP"); }
        run(120000);
        for (int w = 0; w < 4; w++) w_cmd(w, "AT+CHUP");
        run(90000);
        CHECK(worst <= 1, "never two watches in a call (%d)", worst);
        CHECK(!hook && sco < 0, "at the end the line is free and the voice link closed");
        CHECK(all(4), "at the end all 4 watches are connected (%d)", links());
    }
    CHECK(max_links <= 5, "never more than 5 links (%d)", max_links);
    CHECK(bufs == 0 || bufs == 1, "no lost memory (%d)", bufs);
    CHECK(bad == 0, "the library is used correctly (%d mistakes)", bad);
    END("4 watches, simulated");
}
