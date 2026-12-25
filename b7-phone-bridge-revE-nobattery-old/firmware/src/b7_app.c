/* Wired phone line <-> HUAWEI TalkBand B7 on the Jieli AC6956C. One task ("app_core") owns the call logic. */
#include "system/includes.h"
#include "app_config.h"
#include "app_task.h"
#include "app_main.h"
#include "asm/gpio.h"
#include "btstack/avctp_user.h"
#include "btstack/btstack_task.h"
#include "btstack/bluetooth.h"
#include "btstack/btstack_error.h"
#include "classic/hci_lmp.h"
#include "bt/bt.h"
#include "bt/bt_emitter.h"
#include "audio_dec.h"
#include "clock_cfg.h"
#include "user_cfg.h"
#include "b7_app.h"
#include "b7_audio.h"
#include "b7_config.h"
#include "phone_fsm.h"
#include "line_dsp.h"

#define LOG_TAG             "[B7]"
#define LOG_INFO_ENABLE
#include "debug.h"

#define MSG_TICK        0x4237
#define EV_ANSWER       1
#define EV_HANGUP       2
#define EV_DIAL         4
#define EV_REDIAL       8
#define EV_FOUND        16
#define AUDIO_MAJOR     4
#define COD_MAJOR(c)    (((c) >> 8) & 0x1F)

/* functions of the SDK that have no public header */
extern void bt_function_select_init(void);
extern void bredr_handle_register(void);
extern void bt_emitter_init(void);
extern void emitter_or_receiver_switch(u8 flag);
extern u8 user_send_at_cmd_prepare(u8 *data, u16 len);
extern void bt_send_pair(u8 en);
extern void esco_dec_close(void);
extern int esco_dec_open(void *param, u8 mute);
extern void cpu_reset(void);
extern void bt_pll_para(u32 osc, u32 sys, u8 low_power, u8 xosc);

static phone_fsm_t s_fsm;
static bool s_ready, s_linked, s_sco;
static ph_call_t s_call;                /* what the headset knows about the call */
static uint32_t s_link_ms, s_ring_ms, s_reconn_ms, s_active_ms;
static uint8_t s_pair;                  /* 0 no, 1 wait until the old link is closed, 2 searching, 3 connecting */
static uint32_t s_pair_ms;
static ph_led_t s_led;
static volatile uint32_t s_ms, s_edges, s_alive, s_ev;
static volatile bool s_tick_posted;
static volatile char s_key;             /* number key pressed on the headset */
static char s_number[32], s_last_number[32];

/* ------------------------------------------------------------ messages to the headset */

static void at_send(const char *s)
{
    char b[80];
    int n = snprintf(b, sizeof(b), "\r\n%s\r\n", s);
    if (n > 0 && n < (int)sizeof(b)) user_send_at_cmd_prepare((u8 *)b, n);
}

/* ------------------------------------------------------------ what the call logic can do */

static void op_hook(bool off) { gpio_write(PIN_HOOK, off); }
static void op_led(ph_led_t l) { s_led = l; }
static void op_dial(const char *d) { b7_voice_dial(d); }

static void op_call(ph_call_t c)
{
    ph_call_t old = s_call;
    if (c == old) return;
    s_call = c;
    s_active_ms = 0;
    log_info("call %d -> %d", old, c);
    if (!s_linked) return;
    switch (c)
    {
    case PH_CALL_INCOMING:
        user_emitter_cmd_prepare(USER_CTRL_HFP_CALL_LAST_NO, 0, NULL);      /* sends "incoming call" */
        s_ring_ms = 2900;                                                   /* first RING after 0.1 s */
        break;
    case PH_CALL_DIALING:
        at_send("+CIEV: 3,2");
        break;
    case PH_CALL_ACTIVE:
        user_emitter_cmd_prepare(USER_CTRL_HFP_CALL_ANSWER, 0, NULL);       /* sends "call active", opens the voice link */
        break;
    default:
        user_emitter_cmd_prepare(USER_CTRL_HFP_CALL_HANGUP, 0, NULL);       /* sends "no call", closes the voice link */
        break;
    }
}

static void op_audio(bool on)
{
    if (!s_linked || on == s_sco) return;
    if (on && s_call == PH_CALL_ACTIVE && s_active_ms < 2000) return;       /* "call active" opens it already */
    user_emitter_cmd_prepare(on ? USER_CTRL_CONN_SCO : USER_CTRL_DISCONN_SCO, 0, NULL);
}

static void op_pair(void)
{
    if (!s_ready) return;
    log_info("pairing");
    if (get_emitter_curr_channel_state()) user_send_cmd_prepare(USER_CTRL_POWER_OFF, 0, NULL);
    else
    {
        user_send_cmd_prepare(USER_CTRL_PAGE_CANCEL, 0, NULL);
        user_send_cmd_prepare(USER_CTRL_CONNECTION_CANCEL, 0, NULL);
    }
    s_pair = 1;
    s_pair_ms = 0;
}

static const ph_ops_t s_ops = {op_hook, op_call, op_audio, op_dial, op_pair, op_led};

/* ------------------------------------------------------------ called by the Bluetooth library (other tasks) */

static void post_ev(uint32_t e)
{
    local_irq_disable();
    s_ev |= e;
    local_irq_enable();
}

static bool is_cmd(const char *p, u16 size, const char *cmd)
{
    u16 n = strlen(cmd);
    return size >= n && !memcmp(p, cmd, n);
}

/* Every command from the headset passes here first. Return 1 = answered here, 0 = the library answers. */
u8 ag_at_cmd_all_by_user(u8 *packet, u16 size)
{
    const char *p = (const char *)packet;
    if (is_cmd(p, size, "ATD"))
    {
        int n = 0;
        p += 3;
        size -= 3;
        if (!size || *p == '>')             /* memory dialling: this board has no phone book */
        {
            at_send("ERROR");
            return 1;
        }
        for (; size && *p != ';' && *p != '\r'; p++, size--)
            if (((*p >= '0' && *p <= '9') || *p == '*' || *p == '#') && n < (int)sizeof(s_number) - 1) s_number[n++] = *p;
        s_number[n] = 0;
        at_send("OK");
        post_ev(EV_DIAL);
        return 1;
    }
    if (is_cmd(p, size, "AT+BLDN"))
    {
        at_send(s_last_number[0] ? "OK" : "ERROR");
        if (s_last_number[0]) post_ev(EV_REDIAL);
        return 1;
    }
    if (is_cmd(p, size, "AT+VTS=") && size > 7)
    {
        s_key = p[7];
        at_send("OK");
        return 1;
    }
    if (is_cmd(p, size, "AT+CLCC"))
    {
        if (s_call != PH_CALL_NONE)
            at_send(s_call == PH_CALL_ACTIVE ? "+CLCC: 1,1,0,0,0" : s_call == PH_CALL_INCOMING ? "+CLCC: 1,1,4,0,0" : "+CLCC: 1,0,2,0,0");
        at_send("OK");
        return 1;
    }
    return 0;
}

/* One found device. Return TRUE = stop searching and connect it. */
static u8 on_found(char *name, u8 len, u8 *addr, u32 cod, char rssi)
{
    char n[32] = {0};
    bool b7;
    if (name && len) memcpy(n, name, len < sizeof(n) - 1 ? len : sizeof(n) - 1);
    b7 = strstr(n, "TalkBand") || strstr(n, "HUAWEI B7");
    log_info("found %s class %x rssi %d", n, cod, (s8)rssi);
    if (s_pair != 2 || !(b7 || (COD_MAJOR(cod) == AUDIO_MAJOR && (s8)rssi >= NEAR_RSSI))) return FALSE;
    post_ev(EV_FOUND);
    return TRUE;
}

/* ------------------------------------------------------------ Bluetooth events, in our own task */

static bool saved_headset(u8 *mac) { return restore_remote_device_info_profile((bd_addr_t *)mac, 1, get_remote_dev_info_index(), REMOTE_SINK); }

static void on_status(struct bt_event *bt)
{
    switch (bt->event)
    {
    case BT_STATUS_INIT_OK:
    {
        u8 mac[6];
        app_bt_hdl.init_ok = 1;
        bt_emitter_init();
        inquiry_result_handle_register((void *)on_found);
        emitter_or_receiver_switch(BT_EMITTER_EN);          /* gateway role; also connects the saved headset */
        s_ready = true;
        if (!saved_headset(mac))                            /* new board: search at once */
        {
            ph_pairing(&s_fsm, true);
            op_pair();
        }
        break;
    }
    case BT_STATUS_PHONE_ACTIVE:                            /* headset button, or the echo of our own command */
        post_ev(EV_ANSWER);
        break;
    case BT_STATUS_PHONE_HANGUP:
        post_ev(EV_HANGUP);
        break;
    case BT_STATUS_SCO_STATUS_CHANGE:
        if (bt->value != 0xff)
        {
            if (s_sco) break;
            s_sco = true;
            b7_voice_start();
            esco_dec_open(&bt->value, 0);
            app_audio_set_volume(APP_AUDIO_STATE_CALL, 15, 1);
        }
        else
        {
            if (!s_sco) break;
            s_sco = false;
            b7_voice_stop();
            esco_dec_close();
        }
        ph_audio(&s_fsm, s_sco);
        break;
    default:
        break;
    }
}

static void on_hci(struct bt_event *bt)
{
    switch (bt->event)
    {
    case HCI_EVENT_USER_CONFIRMATION_REQUEST:
    case HCI_EVENT_PIN_CODE_REQUEST:
        bt_send_pair(1);
        break;
    case HCI_EVENT_INQUIRY_COMPLETE:
        if (s_pair == 2)                                    /* nothing found */
        {
            s_pair = 0;
            user_send_cmd_prepare(USER_CTRL_WRITE_CONN_ENABLE, 0, NULL);
            ph_pairing(&s_fsm, false);
        }
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------------ every 10 ms */

static void link_step(void)
{
    /* the gateway channel must be up for 1 s: then the start-up talk between both sides is finished */
    if (get_emitter_curr_channel_state() & HFP_AG_CH)
    {
        if (!s_linked && (s_link_ms += 10) >= 1000)
        {
            s_linked = true;
            s_pair = 0;
            s_call = PH_CALL_NONE;
            log_info("headset connected");
            at_send("+BSIR: 0");                            /* the headset plays its own ring sound */
            ph_headset(&s_fsm, true);
        }
    }
    else
    {
        s_link_ms = 0;
        if (s_linked)
        {
            s_linked = false;
            s_reconn_ms = (RECONNECT_S - 3) * 1000;
            log_info("headset lost");
            ph_headset(&s_fsm, false);
        }
    }
}

static void search_step(void)
{
    u8 length = PAIR_TIME_S * 100 / 128;                    /* unit 1.28 s */
    if (!s_ready || s_linked) return;
    if (!s_pair)
    {
        u8 mac[6];
        if ((s_reconn_ms += 10) < RECONNECT_S * 1000 || s_link_ms) return;
        s_reconn_ms = 0;
        if (saved_headset(mac)) user_send_cmd_prepare(USER_CTRL_START_CONNEC_VIA_ADDR, 6, mac);
        return;
    }
    s_pair_ms += 10;
    if (s_pair == 1 && s_pair_ms >= 300 && (!hci_standard_connect_check() || s_pair_ms >= 5000))
    {
        user_send_cmd_prepare(USER_CTRL_DEL_ALL_REMOTE_INFO, 0, NULL);
        user_send_cmd_prepare(USER_CTRL_WRITE_SCAN_DISABLE, 0, NULL);
        user_send_cmd_prepare(USER_CTRL_WRITE_CONN_DISABLE, 0, NULL);
        user_send_cmd_prepare(USER_CTRL_SEARCH_DEVICE, 1, &length);
        s_pair = 2;
        s_pair_ms = 0;
    }
    else if (s_pair >= 2 && s_pair_ms >= (PAIR_TIME_S + 15) * 1000)
    {
        s_pair = 0;
        ph_pairing(&s_fsm, false);
    }
}

static void event_step(void)
{
    uint32_t ev;
    char key;
    local_irq_disable();
    ev = s_ev;
    s_ev = 0;
    key = s_key;
    s_key = 0;
    local_irq_enable();

    if (ev & EV_FOUND)
    {
        s_pair = 3;
        s_pair_ms = PAIR_TIME_S * 1000;                     /* 15 s to connect */
    }
    if ((ev & EV_ANSWER) && s_fsm.st == PH_RINGING)
    {
        s_call = PH_CALL_ACTIVE;                            /* the library has already told the headset */
        s_active_ms = 0;
        ph_answer(&s_fsm);
    }
    if ((ev & EV_HANGUP) && s_call != PH_CALL_NONE)
    {
        s_call = PH_CALL_NONE;
        ph_hangup(&s_fsm);
    }
    if (ev & EV_REDIAL) strcpy(s_number, s_last_number);
    if ((ev & (EV_DIAL | EV_REDIAL)) && s_number[0])
    {
        strcpy(s_last_number, s_number);
        if (!ph_dial(&s_fsm, s_number)) at_send("+CIEV: 3,0");
    }
    if (key) ph_dtmf(&s_fsm, key);
}

static void every_10ms(uint32_t ms)
{
    uint32_t edges;
    int t = b7_voice_tone();
    local_irq_disable();
    edges = s_edges;
    s_edges = 0;
    local_irq_enable();

    event_step();
    link_step();
    search_step();
    ph_tick(&s_fsm, edges, !gpio_read(PIN_KEY));
    ph_line_tone(&s_fsm, t == LD_TONE_BUSY, t == LD_TONE_CONTINUOUS, 10);

    if (s_active_ms < 60000) s_active_ms += 10;
    if (s_linked && s_call == PH_CALL_INCOMING && (s_ring_ms += 10) >= 3000)
    {
        s_ring_ms = 0;
        at_send("RING");
    }
    if (s_linked && s_call == PH_CALL_ACTIVE && s_active_ms == 200) at_send("+CIEV: 3,0");     /* call set-up is finished */

    gpio_write(PIN_LED, s_led == PH_LED_ON || (s_led == PH_LED_SLOW && ms % 2000 < 100) || (s_led == PH_LED_FAST && ms % 250 < 125));
}

/* ------------------------------------------------------------ timers and start */

/* Timer interrupt, every 2 ms: counts ring pulses. It also guards the phone line: if the call logic stops
   for 5 s, release the line and restart. (A frozen processor is caught by the 4 s hardware watchdog;
   after a reset the hook pin floats and the line switch is open.) */
static void fast_timer(void *p)
{
    static bool high = true;
    static uint32_t seen, stuck;
    bool h = gpio_read(PIN_RING);
    if (high && !h) s_edges++;
    high = h;
    s_ms += 2;
    stuck = s_alive == seen ? stuck + 2 : 0;
    seen = s_alive;
    if (s_ready && stuck > 5000)
    {
        gpio_write(PIN_HOOK, 0);
        cpu_reset();
    }
}

static void slow_timer(void *p)
{
    if (s_tick_posted) return;
    s_tick_posted = true;
    if (os_taskq_post_msg("app_core", 1, MSG_TICK)) s_tick_posted = false;
}

static void pins_init(void)
{
    gpio_direction_output(PIN_HOOK, 0);
    gpio_direction_output(PIN_LED, 0);
    gpio_set_pull_down(PIN_KEY, 0);
    gpio_set_pull_up(PIN_KEY, 1);
    gpio_set_die(PIN_KEY, 1);
    gpio_set_direction(PIN_KEY, 1);
    gpio_set_pull_down(PIN_RING, 0);
    gpio_set_pull_up(PIN_RING, 0);          /* 47 k resistor on the board */
    gpio_set_die(PIN_RING, 1);
    gpio_set_direction(PIN_RING, 1);
}

/* Button held while USB is plugged in: restart in the USB flash mode that is built into the chip (same steps as the SDK). */
extern void nvram_set_boot_state(u32 state);
extern void hw_mmu_disable(void);
extern void ram_protect_close(void);
AT(.volatile_ram_code)
static __attribute__((noinline)) void enter_usb_flash_mode(void)
{
    local_irq_disable();
    ram_protect_close();
    hw_mmu_disable();
    nvram_set_boot_state(2);
    JL_CLOCK->PWR_CON |= (1 << 4);
    while (1);
}

static bool key_held_at_start(void)
{
    for (int i = 0; i < 100; i++)
    {
        os_time_dly(1);                     /* 10 ms */
        if (gpio_read(PIN_KEY)) return false;
    }
    return true;
}

void b7_app_main(void)
{
    int msg[32];
    uint32_t done = 0;

    pins_init();
    if (key_held_at_start()) enter_usb_flash_mode();
    ph_init(&s_fsm, &s_ops);
    app_var.aec_mic_gain = LINE_RX_GAIN;
    app_var.aec_dac_gain = LINE_TX_GAIN;
    app_var.call_volume = 15;
    strcpy((char *)bt_get_local_name(), BT_NAME);

    clock_idle(BT_IDLE_CLOCK);
    bt_pll_para(TCFG_CLOCK_OSC_HZ, clk_get("sys"), 0, 0);
    bt_function_select_init();
    bredr_handle_register();
    btstack_init();

    sys_hi_timer_add(NULL, fast_timer, 2);
    sys_timer_add(NULL, slow_timer, 10);
    done = s_ms;

    for (;;)
    {
        app_task_get_msg(msg, ARRAY_SIZE(msg), 1);
        if (msg[0] == APP_MSG_SYS_EVENT)
        {
            struct sys_event *e = (struct sys_event *)(msg + 1);
            if (e->type == SYS_BT_EVENT && (u32)e->arg == SYS_BT_EVENT_TYPE_CON_STATUS) on_status(&e->u.bt);
            else if (e->type == SYS_BT_EVENT && (u32)e->arg == SYS_BT_EVENT_TYPE_HCI_STATUS) on_hci(&e->u.bt);
        }
        else s_tick_posted = false;
        if (s_ms - done > 1000) done = s_ms - 10;       /* after a long pause do not run hundreds of steps */
        while (s_ms - done >= 10)
        {
            done += 10;
            s_alive++;
            every_10ms(done);
        }
    }
}
