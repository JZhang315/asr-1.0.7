/* Wired phone line <-> HUAWEI TalkBand B7. One thread owns the call logic. */
#include <rtthread.h>
#include <rtdevice.h>
#include <string.h>
#include <stddef.h>
#include "bf0_hal.h"
#include "drv_io.h"
#include "drv_gpio.h"
#include "bf0_sibles.h"
#include "bts2_app_inc.h"
#include "bt_connection_manager.h"
#include "app_config.h"
#include "phone_fsm.h"
#include "line_dsp.h"
#include "audio_glue.h"

#define DBG_TAG "app"
#define DBG_LVL DBG_INFO
#include <rtdbg.h>

#define NO_CH   0xFFFF
#define COD_MAJOR(c)  (((c) >> 8) & 0x1F)
#define COD_AUDIO     4

typedef struct
{
    uint16_t type, id, len;
    uint32_t data[];            /* 32-bit aligned copy of the SDK structure */
} ev_t;

static rt_mq_t      s_mq;
static phone_fsm_t  s_fsm;
static uint16_t     s_ch = NO_CH;           /* gateway channel, NO_CH = headset not connected */
static bd_addr_t    s_peer;
static bool         s_ready, s_found, s_searching;
static uint32_t     s_pair_ms, s_reconn_ms;
static volatile uint16_t s_edges;
static hfp_cind_status_t s_cind = {.service_status = 1, .batt_level = 5, .signal = 5};
static char         s_last_number[32];
static ph_led_t     s_led;

void HAL_MspInit(void) { BSP_IO_Init(); }

/* never let the SDK answer calls by itself */
uint8_t bt_hfp_ag_set_auto_answer_call_default(void) { return 0; }

/* ------------------------------------------------------------ what the call logic can do */

static void op_hook(bool off) { rt_pin_write(PIN_HOOK, off ? PIN_HIGH : PIN_LOW); }
static void op_led(ph_led_t l) { s_led = l; }
static void op_dial(const char *d) { glue_dial(d); }

static void op_call(ph_call_t c)
{
    HFP_CALL_INFO_T ci;
    s_cind.call = c == PH_CALL_ACTIVE;
    s_cind.callsetup = c == PH_CALL_INCOMING ? 1 : c == PH_CALL_DIALING ? 2 : 0;
    LOG_I("call=%d setup=%d", s_cind.call, s_cind.callsetup);
    if (s_ch == NO_CH) return;
    memset(&ci, 0, sizeof(ci));
    ci.mux_id = (U8)s_ch;
    ci.num_active = s_cind.call;
    ci.callsetup_state = s_cind.callsetup;
    ci.phone_type = PHONE_NUMBER_TYPE_UNKNOWN;
    bt_interface_phone_state_changed(&ci);
}

static void op_audio(bool on)
{
    bt_hfp_audio_switch_t a;
    if (s_ch == NO_CH) return;
    memset(&a, 0, sizeof(a));
    memcpy(&a.peer_addr, &s_peer, sizeof(a.peer_addr));
    a.type = on ? 0 : 1;
    bt_interface_ag_audio_switch(&a);
}

static void op_pair(void)
{
    bt_start_inquiry_ex_t q = {.dev_cls_mask = 0, .max_timeout = PAIR_TIME_S, .max_rsp = 0};
    if (!s_ready) return;
    LOG_I("pairing");
    if (s_ch != NO_CH) bt_interface_disc_ext((unsigned char *)&s_peer, BT_PROFILE_HFP);
    bt_cm_delete_bonded_devs();
    s_found = false;
    s_searching = true;
    s_pair_ms = PAIR_TIME_S * 1000 + 15000;
    bt_interface_start_inquiry_ex(&q);
}

static const ph_ops_t s_ops = {op_hook, op_call, op_audio, op_dial, op_pair, op_led};

/* ------------------------------------------------------------ Bluetooth */

static int bt_event(uint16_t type, uint16_t id, uint8_t *data, uint16_t len)   /* called from the Bluetooth thread */
{
    ev_t *e = rt_malloc(sizeof(ev_t) + len + 1);
    if (!e) return -1;
    e->type = type;
    e->id = id;
    e->len = data ? len : 0;
    if (e->len) memcpy(e->data, data, len);
    ((uint8_t *)e->data)[e->len] = 0;
    if (rt_mq_send(s_mq, &e, sizeof(e)) != RT_EOK)
    {
        rt_free(e);
        return -1;
    }
    return 0;
}

static bool is_headset(const bt_notify_remote_device_info_t *d)
{
    return COD_MAJOR(d->dev_cls) == COD_AUDIO || strstr(d->bt_name, "TalkBand") || strstr(d->bt_name, "HUAWEI B7");
}

static void connect_peer(void)
{
    s_reconn_ms = 0;
    bt_interface_conn_to_source_ext((unsigned char *)&s_peer, BT_PROFILE_HFP);
}

static bool bonded_peer(void)
{
    bt_cm_bonded_dev_t *b = bt_cm_get_bonded_dev();
    if (!b) return false;
    for (int i = 0; i < BT_CM_MAX_BOND; i++)
        if (b->info[i].is_use)
        {
            bt_addr_convert_to_general(&b->info[i].bd_addr, &s_peer);
            return true;
        }
    return false;
}

static void on_common(const ev_t *e)
{
    switch (e->id)
    {
    case BT_NOTIFY_COMMON_BT_STACK_READY:
        s_ready = true;
        bt_interface_set_local_name(strlen(APP_BT_NAME), (void *)APP_BT_NAME);
        if (bonded_peer()) s_reconn_ms = (RECONNECT_S - 2) * 1000;     /* first try after 2 s */
        else                                                            /* new board: search at once */
        {
            ph_pairing(&s_fsm, true);
            op_pair();
        }
        break;
    case BT_NOTIFY_COMMON_DISCOVER_IND:
    {
        const bt_notify_remote_device_info_t *d = (const void *)e->data;
        if (e->len < sizeof(*d)) break;
        LOG_I("found %s class %x", d->bt_name, d->dev_cls);
        if (s_searching && !s_found && is_headset(d))
        {
            memcpy(&s_peer, &d->mac, sizeof(s_peer));
            s_found = true;
            bt_interface_stop_inquiry();
        }
        break;
    }
    case BT_NOTIFY_COMMON_INQUIRY_CMP:
        if (!s_searching) break;
        s_searching = false;
        if (s_found) connect_peer();
        else
        {
            s_pair_ms = 0;
            ph_pairing(&s_fsm, false);
        }
        break;
    case BT_NOTIFY_COMMON_SCO_CONNECTED:
        ph_audio(&s_fsm, true);
        break;
    case BT_NOTIFY_COMMON_SCO_DISCONNECTED:
        ph_audio(&s_fsm, false);
        break;
    default:
        break;
    }
}

/* Some SDK events carry only the 1-byte channel, others the full structure: check the length before use. */
static const char *arg_text(const ev_t *e, char *out, int size)
{
    const bt_notify_ag_at_arg_t *a = (const void *)e->data;
    const int head = offsetof(bt_notify_ag_at_arg_t, payload);
    int n = 0;
    if (e->len > head)
    {
        n = a->payload_len;
        if (n > e->len - head) n = e->len - head;
        if (n > size - 1) n = size - 1;
        memcpy(out, a->payload, n);
    }
    out[n] = 0;
    return out;
}

static uint16_t req_ch(const ev_t *e)       /* channel of a status request: always the first byte */
{
    return e->len ? *(const uint8_t *)e->data : 0;
}

static void on_gateway(const ev_t *e)
{
    char s[32];
    switch (e->id)
    {
    case BT_NOTIFY_AG_PROFILE_CONNECTED:
    {
        const bt_notify_profile_state_info_t *p = (const void *)e->data;
        s_ch = p->profile_channel;
        memcpy(&s_peer, &p->mac, sizeof(s_peer));
        s_pair_ms = 0;
        LOG_I("headset connected");
        ph_headset(&s_fsm, true);
        break;
    }
    case BT_NOTIFY_AG_PROFILE_DISCONNECTED:
        s_ch = NO_CH;
        s_reconn_ms = (RECONNECT_S - 3) * 1000;
        LOG_I("headset disconnected");
        ph_headset(&s_fsm, false);
        break;
    case BT_NOTIFY_AG_ANSWER_CALL_REQ:
        ph_answer(&s_fsm);
        break;
    case BT_NOTIFY_AG_HANGUP_CALL_REQ:
        ph_hangup(&s_fsm);
        break;
    case BT_NOTIFY_AG_MAKE_CALL_REQ:
    {
        bool ok;
        arg_text(e, s, sizeof(s));
        if (!s[0]) rt_strncpy(s, s_last_number, sizeof(s));             /* redial */
        else rt_strncpy(s_last_number, s, sizeof(s_last_number));
        ok = ph_dial(&s_fsm, s);
        bt_interface_make_call_res(s_ch, ok ? BTS2_SUCC : BTS2_FAILED);
        break;
    }
    case BT_NOTIFY_AG_RECV_DTMF_KEY:
        if (arg_text(e, s, sizeof(s))[0]) ph_dtmf(&s_fsm, s[0]);
        break;
    case BT_NOTIFY_AG_GET_INDICATOR_STATUS_REQ:                         /* arrives before "connected" */
        bt_interface_get_all_indicator_info_res(req_ch(e), &s_cind);
        break;
    case BT_NOTIFY_AG_GET_ALL_REMT_CALLS_INFO_REQ:
    {
        hfp_phone_call_info_t c;
        hfp_remote_calls_info_t l = {.num_call = 0, .calls = &c};
        memset(&c, 0, sizeof(c));
        if (s_cind.call || s_cind.callsetup)
        {
            c.call_idx = 1;
            c.call_dir = s_cind.callsetup != 2;
            c.call_status = s_cind.call ? 0 : s_cind.callsetup == 1 ? 4 : 2;
            c.phone_info.type = PHONE_NUMBER_TYPE_UNKNOWN;
            l.num_call = 1;
        }
        bt_interface_remote_call_info_res(req_ch(e), &l);
        break;
    }
    case BT_NOTIFY_AG_GET_LOCAL_PHONE_INFO_REQ:
    {
        hfp_phone_number_t n;
        memset(&n, 0, sizeof(n));
        n.type = PHONE_NUMBER_TYPE_UNKNOWN;
        bt_interface_local_phone_info_res(req_ch(e), &n);
        break;
    }
    case BT_NOTIFY_AG_EXTERN_AT_CMD_KEY_REQ:                            /* unknown vendor command: answer "ERROR" */
        if (s_ch != NO_CH) bt_interface_make_call_res(s_ch, BTS2_FAILED);
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------------ pins and main loop */

static void ring_irq(void *arg)
{
    (void)arg;
    s_edges++;
}

static void pins_init(void)
{
    HAL_PIN_Set(PAD_PA00 + PIN_HOOK, GPIO_A0 + PIN_HOOK, PIN_PULLDOWN, 1);
    HAL_PIN_Set(PAD_PA00 + PIN_LED, GPIO_A0 + PIN_LED, PIN_NOPULL, 1);
    HAL_PIN_Set(PAD_PA00 + PIN_KEY, GPIO_A0 + PIN_KEY, PIN_PULLUP, 1);
    HAL_PIN_Set(PAD_PA00 + PIN_RING, GPIO_A0 + PIN_RING, PIN_NOPULL, 1);   /* 47 k resistor on the board */
    rt_pin_mode(PIN_HOOK, PIN_MODE_OUTPUT);
    rt_pin_write(PIN_HOOK, PIN_LOW);
    rt_pin_mode(PIN_LED, PIN_MODE_OUTPUT);
    rt_pin_mode(PIN_KEY, PIN_MODE_INPUT);
    rt_pin_mode(PIN_RING, PIN_MODE_INPUT);
    rt_pin_attach_irq(PIN_RING, PIN_IRQ_MODE_FALLING, ring_irq, RT_NULL);
    rt_pin_irq_enable(PIN_RING, PIN_IRQ_ENABLE);
}

/* Safety: if the call logic ever stops running, release the phone line and restart. Runs in the timer interrupt.
   (A completely frozen processor is caught by the hardware watchdog, 10 s; the hook pin then falls low.) */
static volatile uint32_t s_alive;
static void guard(void *arg)
{
    static uint32_t last, stuck;
    (void)arg;
    stuck = s_alive == last ? stuck + 1 : 0;
    last = s_alive;
    if (stuck >= 5)
    {
        rt_pin_write(PIN_HOOK, PIN_LOW);
        HAL_PMU_Reboot();
    }
}

static void led_step(uint32_t ms)
{
    bool on = s_led == PH_LED_ON || (s_led == PH_LED_SLOW && ms % 2000 < 100) || (s_led == PH_LED_FAST && ms % 250 < 125);
    rt_pin_write(PIN_LED, on ? PIN_HIGH : PIN_LOW);
}

static void every_10ms(uint32_t ms)
{
    rt_base_t lv = rt_hw_interrupt_disable();
    uint16_t edges = s_edges;
    s_edges = 0;
    rt_hw_interrupt_enable(lv);

    ph_tick(&s_fsm, edges, rt_pin_read(PIN_KEY) == PIN_LOW);
    int t = glue_tone();
    ph_line_tone(&s_fsm, t == LD_TONE_BUSY, t == LD_TONE_CONTINUOUS, 10);
    led_step(ms);

    if (s_pair_ms)
    {
        s_pair_ms -= 10;
        if (!s_pair_ms) ph_pairing(&s_fsm, false);
    }
    else if (s_ready && s_ch == NO_CH && !s_searching)
    {
        s_reconn_ms += 10;
        if (s_reconn_ms >= RECONNECT_S * 1000)
        {
            s_reconn_ms = 0;
            if (bonded_peer()) connect_peer();
        }
    }
}

int main(void)
{
    static struct rt_timer t;
    uint32_t ms = 0;
    pins_init();
    rt_timer_init(&t, "guard", guard, RT_NULL, rt_tick_from_millisecond(1000), RT_TIMER_FLAG_PERIODIC | RT_TIMER_FLAG_HARD_TIMER);
    rt_timer_start(&t);
    ph_init(&s_fsm, &s_ops);
    s_mq = rt_mq_create("app", sizeof(ev_t *), 32, RT_IPC_FLAG_FIFO);
    RT_ASSERT(s_mq);
    bt_interface_register_bt_event_notify_callback(bt_event);
    sifli_ble_enable();

    rt_tick_t next = rt_tick_get() + rt_tick_from_millisecond(10);
    for (;;)
    {
        ev_t *e;
        rt_int32_t wait = (rt_int32_t)(next - rt_tick_get());
        if (wait > 0 && rt_mq_recv(s_mq, &e, sizeof(e), wait) == RT_EOK)
        {
            if (e->type == BT_NOTIFY_COMMON) on_common(e);
            else if (e->type == BT_NOTIFY_HFP_AG) on_gateway(e);
            rt_free(e);
        }
        while ((rt_int32_t)(next - rt_tick_get()) <= 0)
        {
            next += rt_tick_from_millisecond(10);
            s_alive++;
            every_10ms(ms += 10);
        }
    }
}
