/* Bluetooth: hands-free gateway for up to MAX_B7 watches with one voice link. Everything here runs in the application task. */
#include "sdk.h"
#include "chip.h"
#include "ag.h"
#include "b7_config.h"

#define NV_WATCH        (WICED_NVRAM_VSID_START + 0x20)     /* + place 0 .. MAX_B7-1 */
#define SCN             1                                   /* our own RFCOMM channel */
#define MTU             255
#define PORTS           7
#define NONE            0xFF
#define PAIR_MS         60000
#define CONNECT_MS      15000
#define NO_SCO          0xFFFF

extern const wiced_bt_cfg_settings_t bt_cfg;
extern const wiced_bt_cfg_buf_pool_t bt_pools[];
extern const wiced_bt_audio_config_buffer_t bt_audio_buffers;
extern const uint8_t bt_sdp[];
extern const uint16_t bt_sdp_size;

typedef struct { uint8_t used, scn, key_type, has_key; uint8_t addr[6]; uint8_t key[16]; } saved_t;     /* in flash */
typedef struct { uint16_t handle; bool listen, open; uint8_t w; } port_t;
typedef struct { uint8_t port; ag_t ag; bool sniff; uint8_t idle_s; uint16_t next_s, tries; } watch_link_t;

static uint8_t any_watch[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static saved_t S[MAX_B7];
static port_t P[PORTS];
static watch_link_t L[MAX_B7];
static bool s_on, s_down;
static int s_battery = 5;
static uint32_t s_ms;

/* one connection attempt at a time */
static int s_try = -1;
static uint32_t s_try_ms;
static wiced_bt_sdp_discovery_db_t *s_db;

/* pairing */
static bool s_pairing, s_inquiry;
static uint32_t s_pair_ms;
static uint8_t s_best[6];
static int s_best_score;

/* the one voice link */
static enum { V_IDLE, V_CODEC, V_OPENING, V_OPEN, V_CLOSING } s_v;
static int s_v_w = -1, s_v_want = -1, s_v_fail;
static uint32_t s_v_ms;
static uint16_t s_sco = NO_SCO;

static const ag_ops_t ag_ops;
static void voice_step(void);
static void listen_ports(void);

/* ---------------------------------------------------------------- list of watches */

static int find(const uint8_t *a)
{
    for (int w = 0; w < MAX_B7; w++) if (S[w].used && !memcmp(S[w].addr, a, 6)) return w;
    return -1;
}

static void save(int w)
{
    wiced_result_t r;
    wiced_hal_write_nvram(NV_WATCH + w, sizeof(S[w]), (uint8_t *)&S[w], &r);
}

static void load(void)
{
    wiced_result_t r;
    for (int w = 0; w < MAX_B7; w++)
        if (wiced_hal_read_nvram(NV_WATCH + w, sizeof(S[w]), (uint8_t *)&S[w], &r) != sizeof(S[w]) || r != WICED_SUCCESS || S[w].used != 1) memset(&S[w], 0, sizeof(S[w]));
}

static bool open_(int w) { return L[w].port != NONE; }

static void drop(int w)                                 /* close the link of this place */
{
    if (open_(w)) wiced_bt_rfcomm_remove_connection(P[L[w].port].handle, WICED_FALSE);
}

static int place_for(const uint8_t *a)                  /* the place of this watch, or a new one */
{
    int w = find(a), best = -1;
    if (w >= 0) return w;
    for (w = 0; w < MAX_B7 && best < 0; w++) if (!S[w].used) best = w;
    if (best < 0)
    {
        for (w = 0; w < MAX_B7; w++) if (w != s_v_w && (best < 0 || bridge_last_used(w) < bridge_last_used(best))) best = w;
        LOG("place %d is given to a new watch\n", best);
        wiced_bt_dev_delete_bonded_device(S[best].addr);
        if (open_(best)) { P[L[best].port].w = NONE; drop(best); L[best].port = NONE; bridge_connected(best, false); }
    }
    memset(&S[best], 0, sizeof(S[best]));
    S[best].used = 1;
    memcpy(S[best].addr, a, 6);
    return best;
}

/* ---------------------------------------------------------------- RFCOMM */

static port_t *port_of(uint16_t handle)
{
    for (int i = 0; i < PORTS; i++) if (P[i].handle && P[i].handle == handle) return &P[i];
    return NULL;
}

static port_t *free_port(void)
{
    for (int i = 0; i < PORTS; i++) if (!P[i].handle) return &P[i];
    return NULL;
}

static int on_data(uint16_t handle, void *data, uint16_t len)
{
    port_t *p = port_of(handle);
    if (p && p->w != NONE)
    {
        L[p->w].idle_s = 0;
        ag_rx(&L[p->w].ag, data, len);
    }
    return len;
}

static void scan_mode(void)
{
    int away = 0;
    for (int w = 0; w < MAX_B7; w++) if (!open_(w)) away++;
    wiced_bt_set_pairable_mode(s_pairing, !s_pairing);
    wiced_bt_dev_set_connectability(!s_down && (away || s_pairing) ? BTM_CONNECTABLE : BTM_NON_CONNECTABLE, 0, 0);
    wiced_bt_dev_set_discoverability(!s_down && s_pairing ? BTM_GENERAL_DISCOVERABLE : BTM_NON_DISCOVERABLE, 0, 0);
}

static void try_end(bool ok)
{
    int w = s_try;
    if (w < 0) return;
    s_try = -1;
    if (s_db) { wiced_bt_free_buffer(s_db); s_db = NULL; }
    if (ok) { L[w].tries = 0; return; }
    S[w].scn = 0;                                       /* ask for the channel again next time */
    if (L[w].tries < 1000) L[w].tries++;
    L[w].next_s = L[w].tries < 10 ? 10 : 60;            /* seconds */
    if (s_pairing && !S[w].has_key) S[w].used = 0;      /* pairing failed: do not keep this place */
}

static void linked(port_t *p, int w)
{
    uint16_t policy = HCI_ENABLE_ROLE_SWITCH | HCI_ENABLE_SNIFF_MODE;
    p->open = true;
    p->w = w;
    L[w].port = p - P;
    L[w].sniff = false;
    L[w].idle_s = 0;
    ag_init(&L[w].ag, &ag_ops, (void *)(intptr_t)w, s_battery);
    wiced_bt_rfcomm_set_data_callback(p->handle, on_data);
    wiced_bt_dev_set_link_policy(S[w].addr, &policy);
    wiced_bt_dev_switch_role(S[w].addr, HCI_ROLE_CENTRAL, NULL);     /* 4 links are only stable when this board gives the clock */
    LOG("watch %d connected\n", w);
}

static void closed(port_t *p)
{
    int w = p->w;
    uint16_t h = p->handle;
    bool was_open = p->open;
    memset(p, 0, sizeof(*p));
    p->w = NONE;
    wiced_bt_rfcomm_remove_connection(h, WICED_TRUE);   /* gives the port back to the library */
    if (w != NONE && was_open)
    {
        LOG("watch %d gone\n", w);
        L[w].port = NONE;
        L[w].next_s = 5;
        if (s_v_w == w && s_v == V_CODEC) { s_v = V_IDLE; audio_sco(false); }
        bridge_connected(w, false);
    }
    else if (w != NONE && w == s_try) try_end(false);
    listen_ports();
    scan_mode();
}

static void on_port(wiced_bt_rfcomm_result_t status, uint16_t handle)
{
    port_t *p = port_of(handle);
    if (!p) return;
    if (status != WICED_BT_RFCOMM_SUCCESS) { closed(p); return; }
    if (p->listen)
    {
        BD_ADDR a;
        uint16_t cid;
        int w;
        if (wiced_bt_rfcomm_check_connection(handle, a, &cid) != WICED_BT_RFCOMM_SUCCESS) return;
        w = find(a);
        if (w < 0 && s_pairing) w = place_for(a);
        if (w < 0 || open_(w))                          /* not a saved watch, or it is connected already */
        {
            wiced_bt_rfcomm_remove_connection(handle, WICED_FALSE);
            return;
        }
        if (s_try == w) try_end(true);
        linked(p, w);
    }
    else
    {
        int w = p->w;
        if (w == NONE || open_(w)) { wiced_bt_rfcomm_remove_connection(handle, WICED_FALSE); return; }
        linked(p, w);
        try_end(true);
    }
    listen_ports();
    scan_mode();
}

static void listen_ports(void)                          /* always one free port more than needed at the moment */
{
    int free_ = 0, away = 0;
    if (s_down) return;
    for (int i = 0; i < PORTS; i++) if (P[i].listen && !P[i].open) free_++;
    for (int w = 0; w < MAX_B7; w++) if (!open_(w)) away++;
    for (; free_ < 2 && free_ < away + (s_pairing ? 1 : 0); free_++)
    {
        port_t *p = free_port();
        if (!p) return;
        p->listen = true;
        p->w = NONE;
        if (wiced_bt_rfcomm_create_connection(UUID_SERVCLASS_AG_HANDSFREE, SCN, WICED_TRUE, MTU, any_watch, &p->handle, on_port) != WICED_BT_RFCOMM_SUCCESS)
        {
            memset(p, 0, sizeof(*p));
            p->w = NONE;
            return;
        }
    }
}

/* ---------------------------------------------------------------- calling a watch */

static void open_port(int w)
{
    port_t *p = free_port();
    if (!p) { try_end(false); return; }
    p->listen = false;
    p->w = w;
    if (wiced_bt_rfcomm_create_connection(UUID_SERVCLASS_HF_HANDSFREE, S[w].scn, WICED_FALSE, MTU, S[w].addr, &p->handle, on_port) != WICED_BT_RFCOMM_SUCCESS)
    {
        memset(p, 0, sizeof(*p));
        p->w = NONE;
        try_end(false);
    }
}

static void on_sdp(uint16_t status)
{
    static wiced_bt_uuid_t hf = {LEN_UUID_16, {UUID_SERVCLASS_HF_HANDSFREE}};
    wiced_bt_sdp_discovery_record_t *rec;
    wiced_bt_sdp_protocol_elem_t pe;
    int w = s_try;
    if (w < 0 || !s_db) return;
    if ((status == WICED_BT_SDP_SUCCESS || status == WICED_BT_SDP_DB_FULL) && (rec = wiced_bt_sdp_find_service_uuid_in_db(s_db, &hf, NULL)) != NULL
        && wiced_bt_sdp_find_protocol_list_elem_in_rec(rec, UUID_PROTOCOL_RFCOMM, &pe) && pe.num_params > 0) S[w].scn = pe.params[0];
    wiced_bt_free_buffer(s_db);
    s_db = NULL;
    if (S[w].scn) open_port(w); else try_end(false);
}

static void call_watch(int w)
{
    static wiced_bt_uuid_t hf = {LEN_UUID_16, {UUID_SERVCLASS_HF_HANDSFREE}};
    static uint16_t attr[] = {ATTR_ID_SERVICE_CLASS_ID_LIST, ATTR_ID_PROTOCOL_DESC_LIST};
    if (s_try >= 0 || open_(w)) return;
    s_try = w;
    s_try_ms = 0;
    LOG("calling watch %d\n", w);
    if (S[w].scn) { open_port(w); return; }
    s_db = (wiced_bt_sdp_discovery_db_t *)wiced_bt_get_buffer(400);
    if (!s_db) { try_end(false); return; }
    wiced_bt_sdp_init_discovery_db(s_db, 400, 1, &hf, 2, attr);
    if (!wiced_bt_sdp_service_search_attribute_request(S[w].addr, s_db, on_sdp)) try_end(false);
}

/* ---------------------------------------------------------------- pairing: the nearest headset that is in pairing mode */

static bool has_text(const uint8_t *p, int n, const char *t)
{
    int k = strlen(t);
    for (int i = 0; i + k <= n; i++) if (!memcmp(p + i, t, k)) return true;
    return false;
}

static void on_inquiry(wiced_bt_dev_inquiry_scan_result_t *r, uint8_t *eir)
{
    int score = -1000;
    if (!r)                                             /* end of the search */
    {
        s_inquiry = false;
        if (s_pairing && s_best_score > -75 && s_try < 0)
        {
            int w = place_for(s_best);
            LOG("new watch %B, place %d\n", s_best, w);
            call_watch(w);
        }
        return;
    }
    if (find(r->remote_bd_addr) >= 0 && S[find(r->remote_bd_addr)].has_key && open_(find(r->remote_bd_addr))) return;
    if ((r->dev_class[1] & 0x1F) == 0x04 && r->rssi != BTM_INQ_RES_IGNORE_RSSI) score = r->rssi;     /* headsets, hands-free */
    for (int i = 0; eir && i < 240 && eir[i]; i += eir[i] + 1)
        if ((eir[i + 1] == 0x08 || eir[i + 1] == 0x09) && has_text(eir + i + 2, eir[i] - 1, "TalkBand")) score = r->rssi + 100;
    if (score > s_best_score)
    {
        s_best_score = score;
        memcpy(s_best, r->remote_bd_addr, 6);
    }
}

static void inquiry(void)
{
    wiced_bt_dev_inq_parms_t q = {.mode = BTM_GENERAL_INQUIRY, .duration = 5, .filter_cond_type = BTM_CLR_INQUIRY_FILTER};
    s_best_score = -1000;
    s_inquiry = wiced_bt_start_inquiry(&q, on_inquiry) == WICED_BT_PENDING;
}

void bt_pair(void)
{
    if (!s_on || s_pairing) return;
    for (int w = 0; w < MAX_B7; w++) if (S[w].has_key) S[w].has_key = 2;     /* 1 = paired in this search */
    s_pairing = true;
    s_pair_ms = 0;
    scan_mode();
    listen_ports();
    if (s_try < 0) inquiry();
}

static void pair_end(void)
{
    if (!s_pairing) return;
    s_pairing = false;
    if (s_inquiry) { wiced_bt_cancel_inquiry(); s_inquiry = false; }
    for (int w = 0; w < MAX_B7; w++) if (S[w].used && !S[w].has_key && !open_(w)) S[w].used = 0;
    scan_mode();
    bridge_pairing_done();
}

void bt_forget_all(void)
{
    for (int w = 0; w < MAX_B7; w++)
    {
        wiced_result_t r;
        if (S[w].used) wiced_bt_dev_delete_bonded_device(S[w].addr);
        drop(w);
        memset(&S[w], 0, sizeof(S[w]));
        wiced_hal_delete_nvram(NV_WATCH + w, &r);
    }
}

/* ---------------------------------------------------------------- voice link */

static void sco_open(bool msbc)
{
    static const wiced_bt_sco_params_t normal = {.max_latency = 12, .packet_types = WICED_SCO_PKT_TYPES_MASK_HV3 | WICED_SCO_PKT_TYPES_MASK_EV3 | WICED_SCO_PKT_TYPES_MASK_EV4 | WICED_SCO_PKT_TYPES_MASK_EV5 | WICED_SCO_PKT_TYPES_MASK_NO_3_EV3 | WICED_SCO_PKT_TYPES_MASK_NO_3_EV5, .retrans_effort = 2, .use_wbs = WICED_FALSE};
    static const wiced_bt_sco_params_t wide = {.max_latency = 13, .packet_types = WICED_SCO_PKT_TYPES_MASK_EV3 | WICED_SCO_PKT_TYPES_MASK_NO_3_EV3 | WICED_SCO_PKT_TYPES_MASK_NO_2_EV5 | WICED_SCO_PKT_TYPES_MASK_NO_3_EV5, .retrans_effort = 2, .use_wbs = WICED_TRUE};
    wiced_bt_sco_params_t par = msbc ? wide : normal;
    if (s_v_fail >= 2) { par = normal; par.packet_types = WICED_SCO_LINK_ONLY_MASK; msbc = false; }     /* last try: the oldest kind of link */
    audio_rate(msbc ? 16000 : 8000);
    s_v_ms = 0;
    s_v = V_OPENING;
    if (wiced_bt_sco_create_as_initiator(S[s_v_w].addr, &s_sco, &par) != WICED_BT_PENDING)
    {
        LOG("voice link not possible\n");
        s_sco = NO_SCO;
        s_v_fail++;
        s_v = V_IDLE;
        audio_sco(false);
        bridge_voice(false);
    }
}

static void voice_step(void)
{
    if (s_v == V_IDLE && s_v_want >= 0 && open_(s_v_want) && L[s_v_want].ag.ready)
    {
        s_v_w = s_v_want;
        s_v_ms = 0;
        audio_sco(true);
        if (L[s_v_w].sniff) wiced_bt_dev_cancel_sniff_mode(S[s_v_w].addr);
        if (L[s_v_w].ag.codec_neg)
        {
            s_v = V_CODEC;
            ag_codec(&L[s_v_w].ag, USE_MSBC && L[s_v_w].ag.msbc && !s_v_fail);
        }
        else sco_open(false);
    }
    else if (s_v == V_CODEC && s_v_want != s_v_w) { s_v = V_IDLE; audio_sco(false); bridge_voice(false); }
    else if (s_v == V_CODEC && s_v_ms > 3000) sco_open(false);
    else if ((s_v == V_OPEN || (s_v == V_OPENING && s_v_ms > 8000)) && (s_v_want != s_v_w || s_v == V_OPENING))
    {
        s_v = V_CLOSING;
        s_v_ms = 0;
        if (wiced_bt_sco_remove(s_sco) != WICED_BT_PENDING) s_v_ms = 3000;
    }
    else if (s_v == V_CLOSING && s_v_ms >= 3000)        /* no answer from the library: the link is gone */
    {
        s_v = V_IDLE;
        s_sco = NO_SCO;
        audio_sco(false);
        bridge_voice(false);
    }
}

void bt_voice(int w, bool on)
{
    s_v_want = on ? w : -1;
    if (on) s_v_fail = 0;
    voice_step();
}

static void on_sco(wiced_bt_management_evt_t ev, wiced_bt_management_evt_data_t *d)
{
    if (ev == BTM_SCO_CONNECTED_EVT && d->sco_connected.sco_index == s_sco)
    {
        LOG("voice link open\n");
        s_v = V_OPEN;
        s_v_fail = 0;
        bridge_voice(true);
        voice_step();
    }
    else if (ev == BTM_SCO_DISCONNECTED_EVT && d->sco_disconnected.sco_index == s_sco)
    {
        bool failed = s_v == V_OPENING;
        LOG("voice link closed\n");
        s_sco = NO_SCO;
        s_v = V_IDLE;
        if (failed && ++s_v_fail < 3 && s_v_want == s_v_w) { voice_step(); return; }
        audio_sco(false);
        bridge_voice(false);
    }
    else if (ev == BTM_SCO_CONNECTION_REQUEST_EVT)      /* only this board opens voice links */
        wiced_bt_sco_accept_connection(d->sco_connection_request.sco_index, WICED_BT_SCO_CONNECTION_REJECT_RESOURCES, NULL);
}

/* ---------------------------------------------------------------- one watch */

static void ag_send(void *ctx, const char *text, int len)
{
    int w = (intptr_t)ctx;
    uint16_t done;
    if (!open_(w)) return;
    L[w].idle_s = 0;
    wiced_bt_rfcomm_write_data(P[L[w].port].handle, (char *)text, len, &done);
}

static void ag_event(void *ctx, ag_event_t ev, const char *arg)
{
    int w = (intptr_t)ctx;
    LOG("watch %d: event %d %s\n", w, ev, (char *)arg);
    switch (ev)
    {
        case AG_READY:  bridge_connected(w, true); break;
        case AG_ANSWER: bridge_answer(w); break;
        case AG_HANGUP: bridge_hangup(w); break;
        case AG_DIAL:   bridge_dial(w, arg); break;
        case AG_REDIAL: bridge_redial(w); break;
        case AG_KEY:    bridge_key(w, arg[0]); break;
        case AG_VOICE_WANTED:
        {
            bool ok = bridge_voice_allowed(w);
            ag_reply(&L[w].ag, ok);
            if (ok) bt_voice(w, true);
            break;
        }
        case AG_CODEC_OK: if (s_v == V_CODEC && w == s_v_w) sco_open(arg[0] == '2'); break;
    }
}

static bool ag_call_text(void *ctx, char *text, int size) { return bridge_current_call((intptr_t)ctx, text, size); }
static const ag_ops_t ag_ops = {ag_send, ag_event, ag_call_text};

void bt_show(int w, ph_call_t c)
{
    if (!open_(w)) return;
    if (c != PH_CALL_NONE && L[w].sniff) wiced_bt_dev_cancel_sniff_mode(S[w].addr);
    ag_show(&L[w].ag, c);
}

void bt_ring(int w, const char *number) { if (open_(w)) ag_ring(&L[w].ag, number); }
void bt_reply(int w, bool ok) { if (open_(w)) ag_reply(&L[w].ag, ok); }

void bt_battery(int level)
{
    s_battery = level;
    for (int w = 0; w < MAX_B7; w++) if (open_(w)) ag_battery(&L[w].ag, level);
}

/* ---------------------------------------------------------------- time */

static void every_second(void)
{
    static int turn;
    for (int w = 0; w < MAX_B7; w++)
    {
        if (open_(w))
        {
            if (L[w].idle_s < 250) L[w].idle_s++;
            if (L[w].idle_s == 6 && !L[w].sniff && L[w].ag.view == PH_CALL_NONE)     /* rest: listen twice a second; saves the battery of the watch */
                wiced_bt_dev_set_sniff_mode(S[w].addr, 400, 800, 4, 1);
        }
        else if (L[w].next_s) L[w].next_s--;
    }
    if (s_try >= 0 || s_pairing || bridge_busy()) return;
    for (int i = 0; i < MAX_B7; i++)
    {
        int w = (turn + i) % MAX_B7;
        if (!S[w].used || open_(w) || L[w].next_s) continue;
        turn = w + 1;
        call_watch(w);
        return;
    }
}

void bt_tick(void)
{
    if (!s_on || s_down) return;
    s_v_ms += 10;
    voice_step();
    if (s_try >= 0 && (s_try_ms += 10) > CONNECT_MS)
    {
        for (int i = 0; i < PORTS; i++) if (P[i].handle && !P[i].listen && !P[i].open && P[i].w == s_try)
        {
            uint16_t h = P[i].handle;
            P[i].handle = 0;
            wiced_bt_rfcomm_remove_connection(h, WICED_TRUE);
        }
        try_end(false);
    }
    if (s_pairing)
    {
        int fresh = 0;
        s_pair_ms += 10;
        for (int w = 0; w < MAX_B7; w++) if (open_(w) && S[w].has_key == 1) fresh++;
        if (s_pair_ms > PAIR_MS || bridge_busy() || (fresh && s_try < 0)) pair_end();
        else if (!s_inquiry && s_try < 0 && s_pair_ms % 1000 == 0) inquiry();
    }
    if ((s_ms += 10) >= 1000) { s_ms = 0; every_second(); }
}

void bt_start(void)                                     /* the library runs, the battery is good: open for the watches */
{
    bool any = false;
    load();
    for (int i = 0; i < PORTS; i++) P[i].w = NONE;
    for (int w = 0; w < MAX_B7; w++) { L[w].port = NONE; L[w].next_s = 1 + w; any |= S[w].used; if (S[w].has_key) S[w].has_key = 2; }
    wiced_bt_sdp_db_init((uint8_t *)bt_sdp, bt_sdp_size);
    wiced_bt_l2cap_set_desire_role(HCI_ROLE_CENTRAL);
    s_on = true;
    listen_ports();
    scan_mode();
    bridge_bt_ready(any);
}

void bt_down(void)
{
    s_down = true;
    if (!s_on) return;
    pair_end();
    if (s_sco != NO_SCO) wiced_bt_sco_remove(s_sco);
    for (int w = 0; w < MAX_B7; w++) drop(w);
    scan_mode();
}

/* ---------------------------------------------------------------- events of the library; main.c passes them on */

wiced_result_t bt_event(wiced_bt_management_evt_t ev, wiced_bt_management_evt_data_t *d)
{
    int w;
    switch (ev)
    {
        case BTM_PAIRING_IO_CAPABILITIES_BR_EDR_REQUEST_EVT:
            d->pairing_io_capabilities_br_edr_request.local_io_cap = BTM_IO_CAPABILITIES_NONE;
            d->pairing_io_capabilities_br_edr_request.auth_req = BTM_AUTH_SINGLE_PROFILE_GENERAL_BONDING_NO;
            break;
        case BTM_USER_CONFIRMATION_REQUEST_EVT:
            wiced_bt_dev_confirm_req_reply(s_pairing ? WICED_BT_SUCCESS : WICED_BT_ERROR, d->user_confirmation_request.bd_addr);
            break;
        case BTM_PIN_REQUEST_EVT:
        {
            static uint8_t pin[4] = {'0', '0', '0', '0'};
            wiced_bt_dev_pin_code_reply(*d->pin_request.bd_addr, s_pairing ? WICED_BT_SUCCESS : WICED_BT_ERROR, 4, pin);
            break;
        }
        case BTM_PAIRED_DEVICE_LINK_KEYS_UPDATE_EVT:
            w = s_pairing ? place_for(d->paired_device_link_keys_update.bd_addr) : find(d->paired_device_link_keys_update.bd_addr);
            if (w < 0) break;
            S[w].key_type = d->paired_device_link_keys_update.key_data.br_edr_key_type;
            memcpy(S[w].key, d->paired_device_link_keys_update.key_data.br_edr_key, 16);
            S[w].has_key = 1;                           /* new: bt_tick() ends the search */
            save(w);
            break;
        case BTM_PAIRED_DEVICE_LINK_KEYS_REQUEST_EVT:
            w = find(d->paired_device_link_keys_request.bd_addr);
            if (w < 0 || !S[w].has_key) return WICED_BT_ERROR;
            memset(&d->paired_device_link_keys_request.key_data, 0, sizeof(d->paired_device_link_keys_request.key_data));
            d->paired_device_link_keys_request.key_data.br_edr_key_type = S[w].key_type;
            memcpy(d->paired_device_link_keys_request.key_data.br_edr_key, S[w].key, 16);
            break;
        case BTM_POWER_MANAGEMENT_STATUS_EVT:
            if ((w = find(d->power_mgmt_notification.bd_addr)) >= 0) L[w].sniff = d->power_mgmt_notification.status == WICED_POWER_STATE_SNIFF;
            break;
        case BTM_SCO_CONNECTED_EVT:
        case BTM_SCO_DISCONNECTED_EVT:
        case BTM_SCO_CONNECTION_REQUEST_EVT:
        case BTM_SCO_CONNECTION_CHANGE_EVT:
            on_sco(ev, d);
            break;
        default:
            break;
    }
    return WICED_BT_SUCCESS;
}
