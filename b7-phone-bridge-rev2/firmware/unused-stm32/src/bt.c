#include "bt.h"
#include "audio.h"
#include "b7_config.h"
#include "btstack.h"
#include "btstack_tlv.h"
#include "classic/btstack_cvsd_plc.h"
#include "classic/hfp_codec.h"
#include <stdio.h>
#include <string.h>

#define TAG_LIST            0x42375231          /* "B7R1" */
#define CONNECT_MAX_MS      25000               /* one try to connect a watch */
#define SNIFF_AFTER_MS      4000
#define COD_MAJOR(c)        (((c) >> 8) & 0x1F)
#define COD_AUDIO           4
#define COD_PHONE           0x5A020C

typedef struct
{
    bool        saved, slc, ready, sniff;
    bd_addr_t   addr;
    hci_con_handle_t acl;
    uint32_t    t_retry;            /* ms until the next try */
    uint32_t    t_idle;             /* ms without a reason to be fast */
    uint32_t    t_up;
    uint32_t    order;              /* from flash: higher = used later */
} slot_t;

typedef struct                      /* in flash */
{
    uint8_t version, n;
    bd_addr_t addr[7];
    uint8_t pol_known;
    char last_number[32];
} saved_t;

bt_settings_t bt_settings;
static const bt_events_t *EV;
static slot_t S[MAX_B7];
static bool s_working, s_busy;
static int s_conn = -1;                         /* slot that is being connected */
static uint32_t s_conn_ms;
static int s_next;

static enum { P_NO, P_SEARCH, P_NAME, P_MAKE_ROOM, P_CONNECT } s_pair;
static uint32_t s_pair_ms;
static bd_addr_t s_target;                      /* watch that is being paired */
static hci_con_handle_t s_target_acl;
#define CANDIDATES 6
static struct { bd_addr_t addr; uint8_t psrm; uint16_t clock; int8_t rssi; bool asked; } s_cand[CANDIDATES];
static int s_ncand;

static int s_audio_w = -1;                      /* watch that shall have the voice link */
static hci_con_handle_t s_sco = HCI_CON_HANDLE_INVALID;
static hci_con_handle_t s_sco_acl = HCI_CON_HANDLE_INVALID;
static bool s_msbc;
static hfp_codec_t s_codec;
static const btstack_sbc_encoder_t *s_enc;
static const btstack_sbc_decoder_t *s_dec;
static btstack_sbc_encoder_bluedroid_t s_enc_ctx;
static btstack_sbc_decoder_bluedroid_t s_dec_ctx;
static btstack_cvsd_plc_state_t s_plc;

static btstack_packet_callback_registration_t s_hci_reg;
static uint8_t s_sdp[150];
static const uint8_t s_codecs[] = {HFP_CODEC_CVSD, HFP_CODEC_MSBC};
static const hfp_ag_indicator_t s_indicators[] =
{
    {1, "service",   0, 1, 1, 0, 0, 0},
    {2, "call",      0, 1, 0, 1, 1, 0},
    {3, "callsetup", 0, 3, 0, 1, 1, 0},
    {4, "battchg",   0, 5, 5, 0, 0, 0},
    {5, "signal",    0, 5, 5, 0, 0, 0},
    {6, "roam",      0, 1, 0, 0, 0, 0},
    {7, "callheld",  0, 2, 0, 1, 1, 0}
};

/* ------------------------------------------------------------ list of watches */

static int by_addr(const bd_addr_t a)
{
    for (int i = 0; i < MAX_B7; i++) if (S[i].saved && !bd_addr_cmp(S[i].addr, a)) return i;
    return -1;
}

static int by_acl(hci_con_handle_t h)
{
    for (int i = 0; i < MAX_B7; i++) if (S[i].saved && S[i].acl == h) return i;
    return -1;
}

int bt_saved(void)
{
    int n = 0;
    for (int i = 0; i < MAX_B7; i++) n += S[i].saved;
    return n;
}

static uint32_t age(int i)      /* bigger = used later */
{
    uint32_t u = EV->last_used(i);
    return u ? 1000 + u : S[i].order;
}

static int oldest(void)
{
    int o = -1;
    for (int i = 0; i < MAX_B7; i++) if (S[i].saved && (o < 0 || age(i) < age(o))) o = i;
    return o;
}

void bt_save(void)
{
    saved_t d;
    const btstack_tlv_t *tlv;
    void *ctx;
    bool done[MAX_B7] = {false};
    memset(&d, 0, sizeof(d));
    d.version = 1;
    for (;;)                        /* last used first */
    {
        int b = -1;
        for (int i = 0; i < MAX_B7; i++) if (S[i].saved && !done[i] && (b < 0 || age(i) > age(b))) b = i;
        if (b < 0) break;
        done[b] = true;
        bd_addr_copy(d.addr[d.n++], S[b].addr);
    }
    d.pol_known = bt_settings.pol_known;
    memcpy(d.last_number, bt_settings.last_number, sizeof(d.last_number));
    btstack_tlv_get_instance(&tlv, &ctx);
    if (tlv)
    {
        saved_t old;
        if (tlv->get_tag(ctx, TAG_LIST, (uint8_t *)&old, sizeof(old)) == (int)sizeof(old) && !memcmp(&old, &d, sizeof(d))) return;
        tlv->store_tag(ctx, TAG_LIST, (const uint8_t *)&d, sizeof(d));
    }
}

static void load(void)
{
    saved_t d;
    const btstack_tlv_t *tlv;
    void *ctx;
    memset(S, 0, sizeof(S));
    for (int i = 0; i < MAX_B7; i++) S[i].acl = HCI_CON_HANDLE_INVALID;
    btstack_tlv_get_instance(&tlv, &ctx);
    if (!tlv || tlv->get_tag(ctx, TAG_LIST, (uint8_t *)&d, sizeof(d)) != (int)sizeof(d) || d.version != 1) return;
    for (int i = 0; i < d.n && i < MAX_B7; i++)
    {
        S[i].saved = true;
        bd_addr_copy(S[i].addr, d.addr[i]);
        S[i].order = 100 - i;
    }
    bt_settings.pol_known = d.pol_known;
    memcpy(bt_settings.last_number, d.last_number, sizeof(d.last_number));
    bt_settings.last_number[sizeof(d.last_number) - 1] = 0;
}

static void forget(int i)
{
    if (S[i].acl != HCI_CON_HANDLE_INVALID) gap_disconnect(S[i].acl);
    if (S[i].slc) EV->connected(i, false, false);
    gap_drop_link_key_for_bd_addr(S[i].addr);
    memset(&S[i], 0, sizeof(S[i]));
    S[i].acl = HCI_CON_HANDLE_INVALID;
    if (s_conn == i) s_conn = -1;
}

/* ------------------------------------------------------------ pairing */

static void pair_end(bool ok)
{
    if (s_pair == P_NO) return;
    s_pair = P_NO;
    gap_set_bondable_mode(0);
    printf("pairing: %s, %d saved\n", ok ? "ok" : "nothing", bt_saved());
    EV->pairing_done(ok);
}

static bool is_b7(const char *name) { return strstr(name, "TalkBand") || strstr(name, "HUAWEI B7"); }

static void pair_connect(void)
{
    int i = by_addr(s_target);
    uint8_t r;
    if (i >= 0 && S[i].acl != HCI_CON_HANDLE_INVALID) { pair_end(false); return; }
    if (i < 0 && bt_saved() == MAX_B7)          /* list full: the watch that was not used for the longest time must go */
    {
        i = oldest();
        printf("pairing: list full, forgetting %s\n", bd_addr_to_str(S[i].addr));
        s_pair = P_MAKE_ROOM;
        s_pair_ms = S[i].acl != HCI_CON_HANDLE_INVALID ? 1500 : 0;
        forget(i);
        if (s_pair_ms) return;                  /* go on when the link is closed */
    }
    gap_drop_link_key_for_bd_addr(s_target);    /* it is in pairing mode: an old key is useless */
    s_pair = P_CONNECT;
    s_pair_ms = CONNECT_MAX_MS;
    s_target_acl = HCI_CON_HANDLE_INVALID;
    r = hfp_ag_establish_service_level_connection(s_target);
    printf("pairing: connect %s (%d)\n", bd_addr_to_str(s_target), r);
    if (r) pair_end(false);
}

static void pair_take(const bd_addr_t a)
{
    bd_addr_copy(s_target, a);
    if (s_pair == P_SEARCH) gap_inquiry_stop();
    pair_connect();
}

static void pair_next_name(void)                /* devices that did not send their name */
{
    for (int i = 0; i < s_ncand; i++)
        if (!s_cand[i].asked)
        {
            s_cand[i].asked = true;
            s_pair = P_NAME;
            s_pair_ms = 8000;
            gap_remote_name_request(s_cand[i].addr, s_cand[i].psrm, s_cand[i].clock | 0x8000);
            return;
        }
    pair_end(false);
}

static void pair_found(const uint8_t *e)
{
    bd_addr_t a;
    char name[64] = {0};
    uint32_t cod = gap_event_inquiry_result_get_class_of_device(e);
    int8_t rssi = gap_event_inquiry_result_get_rssi_available(e) ? gap_event_inquiry_result_get_rssi(e) : -127;
    bool named = gap_event_inquiry_result_get_name_available(e);
    int i;
    if (s_pair != P_SEARCH) return;
    gap_event_inquiry_result_get_bd_addr(e, a);
    if (named) memcpy(name, gap_event_inquiry_result_get_name(e), btstack_min(sizeof(name) - 1, gap_event_inquiry_result_get_name_len(e)));
    i = by_addr(a);
    if (i >= 0 && S[i].acl != HCI_CON_HANDLE_INVALID) return;               /* is connected already */
    printf("found %s class %06x rssi %d '%s'\n", bd_addr_to_str(a), (unsigned)cod, rssi, name);
    if (is_b7(name) || (COD_MAJOR(cod) == COD_AUDIO && rssi >= NEAR_RSSI)) { pair_take(a); return; }
    if (named || COD_MAJOR(cod) != COD_AUDIO) return;
    for (i = 0; i < s_ncand; i++) if (!bd_addr_cmp(s_cand[i].addr, a)) return;
    if (s_ncand == CANDIDATES) return;
    bd_addr_copy(s_cand[s_ncand].addr, a);
    s_cand[s_ncand].psrm = gap_event_inquiry_result_get_page_scan_repetition_mode(e);
    s_cand[s_ncand].clock = gap_event_inquiry_result_get_clock_offset(e);
    s_cand[s_ncand].asked = false;
    s_ncand++;
}

void bt_pair(void)
{
    if (!s_working || s_pair != P_NO) return;
    printf("pairing: search\n");
    s_pair = P_SEARCH;
    s_pair_ms = (PAIR_TIME_S + 10) * 1000;
    s_ncand = 0;
    gap_set_bondable_mode(1);
    gap_inquiry_start((PAIR_TIME_S * 100 + 64) / 128);
}

void bt_pair_stop(void)
{
    if (s_pair == P_SEARCH) gap_inquiry_stop();
    if (s_pair == P_CONNECT) return;            /* let it finish */
    pair_end(false);
}

void bt_clear(void)
{
    for (int i = 0; i < MAX_B7; i++) if (S[i].saved) forget(i);
    gap_delete_all_link_keys();
    if (s_pair != P_NO)
    {
        if (s_pair == P_SEARCH) gap_inquiry_stop();
        s_pair = P_NO;
        gap_set_bondable_mode(0);
    }
    bt_save();
    printf("all watches forgotten\n");
}

/* ------------------------------------------------------------ voice */

static void voice_pcm(int16_t *data, int n, int channels, int rate, void *ctx)
{
    UNUSED(channels); UNUSED(rate); UNUSED(ctx);
    audio_bt_in(data, n);
}

static void voice_start(hci_con_handle_t h, uint8_t codec)
{
    s_sco = h;
    s_msbc = codec == HFP_CODEC_MSBC;
    if (s_msbc)
    {
        s_dec = btstack_sbc_decoder_bluedroid_init_instance(&s_dec_ctx);
        s_dec->configure(&s_dec_ctx, SBC_MODE_mSBC, &voice_pcm, NULL);
        s_enc = btstack_sbc_encoder_bluedroid_init_instance(&s_enc_ctx);
        hfp_codec_init_msbc_with_codec(&s_codec, s_enc, &s_enc_ctx);
    }
    else btstack_cvsd_plc_init(&s_plc);
    audio_bt_start(s_msbc ? 16000 : 8000);
    hci_request_sco_can_send_now_event();
}

static void voice_stop(void)
{
    s_sco = s_sco_acl = HCI_CON_HANDLE_INVALID;
    audio_bt_stop();
}

static void voice_send(void)
{
    int len, n;
    uint8_t *p;
    if (s_sco == HCI_CON_HANDLE_INVALID) return;
    len = hci_get_sco_packet_length_for_connection(s_sco);
    n = len - 3;
    hci_reserve_packet_buffer();
    p = hci_get_outgoing_packet_buffer();
    if (s_msbc)
    {
        uint8_t *q = p + 3;
        int left = n;
        while (left > 0)
        {
            int k;
            if (hfp_codec_can_encode_audio_frame_now(&s_codec))
            {
                int16_t pcm[120];
                audio_bt_out(pcm, 120);
                hfp_codec_encode_audio_frame(&s_codec, pcm);
            }
            k = btstack_min(hfp_codec_num_bytes_available(&s_codec), left);
            hfp_codec_read_from_stream(&s_codec, q, k);
            q += k;
            left -= k;
        }
    }
    else
    {
        int16_t pcm[128];
        audio_bt_out(pcm, n / 2);
        for (int i = 0; i < n / 2; i++) little_endian_store_16(p, 3 + 2 * i, (uint16_t)pcm[i]);
    }
    little_endian_store_16(p, 0, s_sco);
    p[2] = (uint8_t)n;
    hci_send_sco_packet_buffer(len);
    hci_request_sco_can_send_now_event();
}

static void voice_receive(uint8_t *p, uint16_t size)
{
    uint8_t status = (p[1] >> 4) & 3;           /* 0 = correct, 1 = possibly wrong, 2 = lost, 3 = partly lost */
    if (size < 3 || (little_endian_read_16(p, 0) & 0x0fff) != s_sco) return;
    if (s_msbc) s_dec->decode_signed_16(&s_dec_ctx, status, p + 3, size - 3);
    else
    {
        int16_t in[128], out[128];
        int n = btstack_min((size - 3) / 2, 128);
        for (int i = 0; i < n; i++) in[i] = (int16_t)little_endian_read_16(p, 3 + 2 * i);
        btstack_cvsd_plc_process_data(&s_plc, status != 0, in, n, out);
        audio_bt_in(out, n);
    }
}

void bt_audio(int w, bool on)
{
    if (on)
    {
        s_audio_w = w;
        if (s_sco == HCI_CON_HANDLE_INVALID && S[w].slc) hfp_ag_establish_audio_connection(S[w].acl);
    }
    else
    {
        s_audio_w = -1;
        if (s_sco_acl != HCI_CON_HANDLE_INVALID) hfp_ag_release_audio_connection(s_sco_acl);
    }
}

/* ------------------------------------------------------------ calls */

void bt_reply(int w, bool ok) { if (S[w].slc) hfp_ag_send_command_result_code(S[w].acl, ok); }

void bt_show(int w, ph_call_t c)
{
    static const uint8_t setup[] = {[PH_CALL_NONE] = 0, [PH_CALL_INCOMING] = 1, [PH_CALL_DIALING] = 2, [PH_CALL_ALERTING] = 3, [PH_CALL_ACTIVE] = 0};
    if (!S[w].slc) return;
    S[w].t_idle = 0;
    hfp_ag_set_call_indicators(S[w].acl, c == PH_CALL_ACTIVE, setup[c]);
}

void bt_ring(int w, const char *number)
{
    if (!S[w].slc) return;
    S[w].t_idle = 0;
    hfp_ag_send_ring_and_clip(S[w].acl, number && !number[0] ? 128 : number && number[0] == '+' ? 145 : 129, number);
}

void bt_battery(int level) { hfp_ag_set_battery_level(level); }

static void on_call_event(hfp_ag_call_event_t event, hci_con_handle_t acl, const char *number)
{
    int w = by_acl(acl);
    if (w < 0 || !S[w].slc)
    {
        if (event != HFP_AG_TERMINATE_CALL_BY_HF) hfp_ag_send_command_result_code(acl, false);
        return;
    }
    switch (event)
    {
    case HFP_AG_INCOMING_CALL_ACCEPTED_BY_HF:   EV->answer(w); break;
    case HFP_AG_TERMINATE_CALL_BY_HF:           EV->hangup(w); break;
    case HFP_AG_OUTGOING_CALL_INITIATED_BY_HF:  EV->dial(w, number); break;
    case HFP_AG_OUTGOING_REDIAL_INITIATED:      EV->redial(w); break;
    default: break;                             /* call waiting commands: this line has only one call */
    }
}

static bool on_current_call(hci_con_handle_t acl, char *buffer, uint16_t size)
{
    int w = by_acl(acl);
    return w >= 0 && EV->current_call(w, buffer, size);
}

static const hfp_ag_call_control_t s_call_control = {on_call_event, on_current_call};

static bool audio_filter(hci_con_handle_t acl)
{
    int w = by_acl(acl);
    return w >= 0 && EV->audio_allowed(w);
}

/* incoming connections: only watches from the list; voice link only for the watch with the call */
static int accept_connection(bd_addr_t addr, hci_link_type_t type)
{
    int w = by_addr(addr);
    if (type != HCI_LINK_TYPE_ACL) return w >= 0 && EV->audio_allowed(w);
    return w >= 0 || (s_pair == P_CONNECT && !bd_addr_cmp(addr, s_target));
}

/* ------------------------------------------------------------ events */

static void slc_up(const bd_addr_t addr, hci_con_handle_t acl)
{
    int w = by_addr(addr);
    if (s_pair == P_CONNECT && !bd_addr_cmp(addr, s_target))
    {
        for (int i = 0; w < 0 && i < MAX_B7; i++) if (!S[i].saved) w = i;
        if (w >= 0)
        {
            S[w].saved = true;
            S[w].order = 500;                   /* newest */
            bd_addr_copy(S[w].addr, addr);
        }
    }
    if (w < 0) { gap_disconnect(acl); return; }
    S[w].acl = acl;
    S[w].slc = true;
    S[w].ready = S[w].sniff = false;
    S[w].t_idle = S[w].t_up = 0;
    if (s_conn == w) s_conn = -1;
    printf("watch %d connected (%s)\n", w, bd_addr_to_str(addr));
    EV->connected(w, true, true);
    if (s_pair == P_CONNECT && !bd_addr_cmp(addr, s_target))
    {
        bt_save();
        pair_end(true);
    }
}

static void slc_down(int w)
{
    if (w < 0 || !S[w].slc) return;
    S[w].slc = S[w].ready = false;
    S[w].t_retry = 3000;
    printf("watch %d lost\n", w);
    EV->connected(w, false, false);
}

static void hfp_event(uint8_t type, uint16_t channel, uint8_t *e, uint16_t size)
{
    bd_addr_t a;
    int w;
    UNUSED(channel); UNUSED(size);
    if (type != HCI_EVENT_PACKET || hci_event_packet_get_type(e) != HCI_EVENT_HFP_META) return;
    switch (hci_event_hfp_meta_get_subevent_code(e))
    {
    case HFP_SUBEVENT_SERVICE_LEVEL_CONNECTION_ESTABLISHED:
        hfp_subevent_service_level_connection_established_get_bd_addr(e, a);
        if (!hfp_subevent_service_level_connection_established_get_status(e))
        {
            slc_up(a, hfp_subevent_service_level_connection_established_get_acl_handle(e));
            break;
        }
        printf("no connection to %s (0x%02x)\n", bd_addr_to_str(a), hfp_subevent_service_level_connection_established_get_status(e));
        if (s_conn >= 0 && !bd_addr_cmp(S[s_conn].addr, a))
        {
            S[s_conn].t_retry = RECONNECT_S * 1000;
            s_conn = -1;
        }
        if (s_pair == P_CONNECT && !bd_addr_cmp(a, s_target)) pair_end(false);
        break;
    case HFP_SUBEVENT_SERVICE_LEVEL_CONNECTION_RELEASED:
        slc_down(by_acl(hfp_subevent_service_level_connection_released_get_acl_handle(e)));
        break;
    case HFP_SUBEVENT_AUDIO_CONNECTION_ESTABLISHED:
        w = by_acl(hfp_subevent_audio_connection_established_get_acl_handle(e));
        if (hfp_subevent_audio_connection_established_get_status(e))
        {
            printf("no voice link (0x%02x)\n", hfp_subevent_audio_connection_established_get_status(e));
            break;                              /* the call logic tries again */
        }
        s_sco_acl = hfp_subevent_audio_connection_established_get_acl_handle(e);
        if (w < 0 || w != s_audio_w)            /* the call has ended in the meantime */
        {
            s_sco = hfp_subevent_audio_connection_established_get_sco_handle(e);
            hfp_ag_release_audio_connection(s_sco_acl);
            break;
        }
        voice_start(hfp_subevent_audio_connection_established_get_sco_handle(e), hfp_subevent_audio_connection_established_get_negotiated_codec(e));
        printf("voice link to watch %d: %s\n", w, s_msbc ? "mSBC" : "CVSD");
        EV->audio(true);
        break;
    case HFP_SUBEVENT_AUDIO_CONNECTION_RELEASED:
        if (hfp_subevent_audio_connection_released_get_sco_handle(e) != s_sco) break;
        voice_stop();
        printf("voice link closed\n");
        EV->audio(false);
        break;
    case HFP_SUBEVENT_TRANSMIT_DTMF_CODES:
    {
        hci_con_handle_t h = hfp_subevent_transmit_dtmf_codes_get_acl_handle(e);
        w = by_acl(h);
        if (w >= 0) EV->key(w, hfp_subevent_transmit_dtmf_codes_get_dtmf(e)[0]);
        hfp_ag_send_dtmf_code_done(h);
        break;
    }
    default: break;
    }
}

static void hci_event(uint8_t type, uint16_t channel, uint8_t *e, uint16_t size)
{
    bd_addr_t a;
    int w;
    UNUSED(channel); UNUSED(size);
    if (type != HCI_EVENT_PACKET) return;
    switch (hci_event_packet_get_type(e))
    {
    case BTSTACK_EVENT_STATE:
        s_working = btstack_event_state_get_state(e) == HCI_STATE_WORKING;
        if (!s_working) break;
        load();
        printf("Bluetooth ready, %d saved\n", bt_saved());
        break;
    case HCI_EVENT_CONNECTION_COMPLETE:
        if (hci_event_connection_complete_get_status(e)) break;
        hci_event_connection_complete_get_bd_addr(e, a);
        w = by_addr(a);
        if (w >= 0)
        {
            S[w].acl = hci_event_connection_complete_get_connection_handle(e);
            S[w].t_up = 0;
        }
        else if (s_pair == P_CONNECT && !bd_addr_cmp(a, s_target)) s_target_acl = hci_event_connection_complete_get_connection_handle(e);
        break;
    case HCI_EVENT_DISCONNECTION_COMPLETE:
    {
        hci_con_handle_t h = hci_event_disconnection_complete_get_connection_handle(e);
        if (h == s_sco)                         /* normally reported by HFP first */
        {
            voice_stop();
            EV->audio(false);
        }
        w = by_acl(h);
        if (w >= 0)
        {
            slc_down(w);
            S[w].acl = HCI_CON_HANDLE_INVALID;
            S[w].sniff = false;
        }
        if (s_pair == P_MAKE_ROOM) s_pair_ms = btstack_min(s_pair_ms, 200);
        break;
    }
    case HCI_EVENT_USER_CONFIRMATION_REQUEST:
        hci_event_user_confirmation_request_get_bd_addr(e, a);
        if (s_pair == P_CONNECT && !bd_addr_cmp(a, s_target)) gap_ssp_confirmation_response(a);
        else gap_ssp_confirmation_negative(a);  /* nobody can pair without the button on the board */
        break;
    case HCI_EVENT_PIN_CODE_REQUEST:
        hci_event_pin_code_request_get_bd_addr(e, a);
        if (s_pair == P_CONNECT && !bd_addr_cmp(a, s_target)) gap_pin_code_response(a, "0000");
        else gap_pin_code_negative(a);
        break;
    case HCI_EVENT_MODE_CHANGE:
        w = by_acl(hci_event_mode_change_get_handle(e));
        if (w >= 0) S[w].sniff = hci_event_mode_change_get_mode(e) == 2;
        break;
    case GAP_EVENT_INQUIRY_RESULT:
        pair_found(e);
        break;
    case GAP_EVENT_INQUIRY_COMPLETE:
        if (s_pair == P_SEARCH) pair_next_name();
        break;
    case HCI_EVENT_REMOTE_NAME_REQUEST_COMPLETE:
        if (s_pair != P_NAME) break;
        hci_event_remote_name_request_complete_get_bd_addr(e, a);
        if (!hci_event_remote_name_request_complete_get_status(e) && is_b7((const char *)hci_event_remote_name_request_complete_get_remote_name(e))) pair_take(a);
        else pair_next_name();
        break;
    default: break;
    }
}

static void sco_packet(uint8_t type, uint16_t channel, uint8_t *p, uint16_t size)
{
    UNUSED(channel);
    if (type == HCI_SCO_DATA_PACKET) voice_receive(p, size);
    else if (type == HCI_EVENT_PACKET && hci_event_packet_get_type(p) == HCI_EVENT_SCO_CAN_SEND_NOW) voice_send();
}

/* ------------------------------------------------------------ every 10 ms */

static void connect_step(void)
{
    if (s_conn >= 0)
    {
        if ((s_conn_ms += 10) < CONNECT_MAX_MS) return;
        printf("watch %d: connecting takes too long\n", s_conn);
        if (S[s_conn].acl != HCI_CON_HANDLE_INVALID) gap_disconnect(S[s_conn].acl);
        S[s_conn].t_retry = RECONNECT_S * 1000;
        s_conn = -1;
    }
    if (s_busy || s_pair != P_NO) return;       /* paging would disturb the ringing, the voice link and the search */
    for (int k = 0; k < MAX_B7; k++)
    {
        int i = (s_next + k) % MAX_B7;
        if (!S[i].saved || S[i].slc || S[i].t_retry) continue;
        if (S[i].acl != HCI_CON_HANDLE_INVALID && S[i].t_up < 3000) continue;       /* it has called us: give it time */
        s_next = i + 1;
        if (hfp_ag_establish_service_level_connection(S[i].addr)) S[i].t_retry = 5000;
        else
        {
            s_conn = i;
            s_conn_ms = 0;
        }
        return;
    }
}

static void link_step(int i)
{
    slot_t *s = &S[i];
    if (s->t_retry) s->t_retry = s->t_retry > 10 ? s->t_retry - 10 : 0;
    if (s->acl != HCI_CON_HANDLE_INVALID && s->t_up < 60000) s->t_up += 10;
    if (!s->slc) return;
    if (s->t_up == 1000 && gap_get_role(s->acl) == HCI_ROLE_SLAVE) gap_request_role(s->addr, HCI_ROLE_MASTER);     /* one master for all links */
    if (i == s_audio_w)
    {
        s->t_idle = 0;
        if (s->sniff)
        {
            s->sniff = false;
            gap_sniff_mode_exit(s->acl);
        }
    }
    else if (!s->sniff && (s->t_idle += 10) >= SNIFF_AFTER_MS)
    {
        s->t_idle = 0;                          /* idle links use little radio time: 0.25 to 0.5 s delay */
        gap_sniff_mode_enter(s->acl, 400, 800, 4, 1);
    }
}

void bt_tick(bool busy)
{
    static bool scan;
    bool want;
    s_busy = busy;
    if (!s_working) { scan = false; return; }
    for (int i = 0; i < MAX_B7; i++) if (S[i].saved) link_step(i);

    if (s_pair != P_NO)
    {
        s_pair_ms = s_pair_ms > 10 ? s_pair_ms - 10 : 0;
        if (!s_pair_ms)
        {
            if (s_pair == P_MAKE_ROOM) pair_connect();
            else if (s_pair == P_NAME) pair_next_name();
            else
            {
                if (s_pair == P_SEARCH) gap_inquiry_stop();
                if (s_pair == P_CONNECT && s_target_acl != HCI_CON_HANDLE_INVALID) gap_disconnect(s_target_acl);
                pair_end(false);
            }
        }
    }
    connect_step();

    want = false;                               /* saved watches may connect to us at any time */
    for (int i = 0; i < MAX_B7; i++) want |= S[i].saved && S[i].acl == HCI_CON_HANDLE_INVALID;
    if (want != scan) gap_connectable_control(scan = want);
}

/* ------------------------------------------------------------ start */

void bt_init(const bt_events_t *ev)
{
    uint32_t features = 1 << HFP_AGSF_EC_NR_FUNCTION | 1 << HFP_AGSF_ABILITY_TO_REJECT_A_CALL | 1 << HFP_AGSF_ENHANCED_CALL_STATUS |
                        1 << HFP_AGSF_CODEC_NEGOTIATION | 1 << HFP_AGSF_ESCO_S4;
    uint8_t codecs = ENABLE_MSBC ? 2 : 1;
    EV = ev;
    for (int i = 0; i < MAX_B7; i++) S[i].acl = HCI_CON_HANDLE_INVALID;

    gap_set_local_name(BT_NAME);
    gap_set_class_of_device(COD_PHONE);
    gap_set_default_link_policy_settings(LM_LINK_POLICY_ENABLE_ROLE_SWITCH | LM_LINK_POLICY_ENABLE_SNIFF_MODE);
    hci_set_master_slave_policy(HCI_ROLE_MASTER);   /* the board is the centre of all links */
    gap_set_allow_role_switch(false);
    gap_set_link_supervision_timeout(0x1f40);       /* 5 s */
    gap_ssp_set_io_capability(SSP_IO_CAPABILITY_DISPLAY_YES_NO);
    gap_ssp_set_auto_accept(0);
    gap_set_bondable_mode(0);
    gap_secure_connections_enable(false);           /* not together with voice links */
    gap_discoverable_control(0);
    gap_register_classic_connection_filter(accept_connection);
    hci_set_inquiry_mode(INQUIRY_MODE_RSSI_AND_EIR);
    hci_set_sco_voice_setting(0x60);                /* 16 bit linear, CVSD */

    l2cap_init();
    rfcomm_init();
    sdp_init();
    hfp_ag_init(1);
    hfp_ag_init_supported_features(features);
    hfp_ag_init_codecs(codecs, s_codecs);
    hfp_ag_init_ag_indicators(sizeof(s_indicators) / sizeof(s_indicators[0]), s_indicators);
    hfp_ag_register_call_control(&s_call_control);
    hfp_set_audio_filter(audio_filter);
    hfp_ag_register_packet_handler(hfp_event);
    hfp_ag_create_sdp_record_with_codecs(s_sdp, sdp_create_service_record_handle(), 1, BT_NAME, 1, features, codecs, s_codecs);
    sdp_register_service(s_sdp);

    s_hci_reg.callback = hci_event;
    hci_add_event_handler(&s_hci_reg);
    hci_register_sco_packet_handler(sco_packet);
}

void bt_power(bool on) { hci_power_control(on ? HCI_POWER_ON : HCI_POWER_OFF); }
bool bt_working(void) { return s_working; }
