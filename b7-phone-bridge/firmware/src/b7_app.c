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
#include "battery.h"
#include "cid.h"
#include "numbers.h"
#include "syscfg_id.h"
#include "asm/charge.h"
#include "asm/adc_api.h"
#include "asm/power_interface.h"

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
#define CFG_NUMBERS     40              /* place in the settings memory, 1..49 are free for us */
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
extern void clr_wdt(void);
extern void bt_pll_para(u32 osc, u32 sys, u8 low_power, u8 xosc);

static phone_fsm_t s_fsm;
static battery_t s_bat;
static cid_t s_cid;
static char s_caller[CID_MAX + 1];      /* number of the present call, empty = not known */
static bool s_ready, s_linked, s_sco;
static ph_call_t s_call;                /* what the headset knows about the call */
static uint32_t s_link_ms, s_ring_ms, s_reconn_ms, s_active_ms;
static uint8_t s_pair;                  /* 0 no, 1 wait until the old link is closed, 2 searching, 3 connecting */
static uint32_t s_pair_ms;
static ph_led_t s_led;
static volatile uint32_t s_ms, s_edges, s_alive, s_ev;
static volatile bool s_tick_posted;
static volatile char s_key;             /* number key pressed on the headset */
static char s_number[32];
static numbers_t s_numbers;             /* remembered, also without power */
static volatile int s_mem;              /* which remembered number */

static void post_ev(uint32_t e)
{
    local_irq_disable();
    s_ev |= e;
    local_irq_enable();
}

/* ------------------------------------------------------------ messages to the headset */

static void at_send(const char *s)
{
    char b[80];
    int n = snprintf(b, sizeof(b), "\r\n%s\r\n", s);
    if (n > 0 && n < (int)sizeof(b)) user_send_at_cmd_prepare((u8 *)b, n);
}

/* ------------------------------------------------------------ what the call logic can do */

/* the voice amplifier gets its supply only while the line is taken: this saves 3 mA of the battery */
static void cid_run(bool on);

static void op_hook(bool off)
{
    if (off) cid_run(false);                /* the voice link needs the input */
    gpio_write(PIN_VOICE_SUPPLY, off);
    gpio_write(PIN_HOOK, off);
}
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

/* Deep sleep. The button or USB starts the board again (like a reset). */
static void board_off(void)
{
    op_hook(false);
    cid_run(false);
    gpio_write(PIN_LED, 0);
    if (s_ready)                            /* say goodbye to the headset, so that it does not search for us */
    {
        user_send_cmd_prepare(USER_CTRL_POWER_OFF, 0, NULL);
        for (int i = 0; i < 100; i++)
        {
            clr_wdt();
            os_time_dly(1);
        }
    }
    power_set_soft_poweroff();
}

static void op_off(void)
{
    if (!get_charge_online_flag()) board_off();             /* with USB the board stays on */
}

static void op_redial(void)
{
    s_mem = 0;
    post_ev(EV_REDIAL);
}

static const ph_ops_t s_ops = {op_hook, op_call, op_audio, op_dial, op_pair, op_led, op_off, op_redial};

static void remember(const char *digits, bool caller)
{
    if (numbers_add(&s_numbers, digits, caller)) syscfg_write(CFG_NUMBERS, &s_numbers, sizeof(s_numbers));
}

/* ------------------------------------------------------------ caller number */

static struct adc_mic_ch s_cid_mic;
static struct audio_adc_output_hdl s_cid_out;
static int16_t s_cid_buf[1024];
static volatile uint32_t s_cid_wr;
static uint32_t s_cid_rd;

/* interrupt: only store the samples */
static void cid_in(void *priv, s16 *data, int len)
{
    for (len /= 2; len > 0; len--) s_cid_buf[s_cid_wr++ & 1023] = *data++;
}

static void cid_run(bool on)
{
    static bool now;
    if (on == now) return;
    now = on;
    if (on)
    {
        cid_init(&s_cid);
        s_cid_rd = s_cid_wr;
        gpio_write(PIN_CID_SUPPLY, 1);
        s_cid_out.handler = cid_in;
        if (audio_mic_open(&s_cid_mic, 8000, CID_RX_GAIN)) return;
        audio_mic_add_output(&s_cid_out);
        audio_mic_start(&s_cid_mic);
    }
    else
    {
        audio_mic_close(&s_cid_mic, &s_cid_out);
        gpio_write(PIN_CID_SUPPLY, 0);
    }
}

/* Listens only while no call is active. Some networks send the number before the first ring, others after it. */
static void cid_step(void)
{
    bool idle = s_fsm.st == PH_IDLE, on = CID_ENABLE && s_linked && !s_sco && (idle || s_fsm.st == PH_RINGING);
    cid_run(on);
    if (on)
    {
        if (s_cid_wr - s_cid_rd > 1024) s_cid_rd = s_cid_wr;        /* too late: samples are lost */
        while (s_cid_rd != s_cid_wr)
        {
            int n = 1024 - (s_cid_rd & 1023), have = s_cid_wr - s_cid_rd;
            if (n > have) n = have;
            cid_feed(&s_cid, s_cid_buf + (s_cid_rd & 1023), n);
            s_cid_rd += n;
        }
        /* tones without a ring after them: somebody dials on the wired telephone */
        if (idle && s_cid.res != CID_NONE && cid_age_ms(&s_cid) > 6000) cid_clear(&s_cid);
        strcpy(s_caller, s_cid.num);
        if (!idle && s_caller[0]) remember(s_caller, true);
        ph_caller(&s_fsm, s_cid.res != CID_NONE);
    }
    else if (idle) s_caller[0] = 0;
}

static void send_clip(void)
{
    char b[48];
    if (!s_caller[0]) return;
    snprintf(b, sizeof(b), "+CLIP: \"%s\",%d", s_caller, s_caller[0] == '+' ? 145 : 129);
    at_send(b);
}

/* ------------------------------------------------------------ battery */

static void op_charge(int ma)
{
    static bool on;
    if (ma) set_charge_mA(ma / 20 - 1);
    if (!!ma == on) return;
    on = !!ma;
    if (on) charge_start();
    else charge_close();
}

static const bat_ops_t s_bat_ops = {op_charge, board_off};

static void battery_second(void)
{
    bat_tick(&s_bat, adc_get_voltage(AD_CH_VBAT) * 4, get_charge_online_flag());
}

/* ------------------------------------------------------------ called by the Bluetooth library (other tasks) */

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
        if (size && *p == '>')              /* memory dialling: >1 = newest number */
        {
            int m = 0;
            for (p++, size--; size && *p >= '0' && *p <= '9' && m < 100; p++, size--) m = m * 10 + *p - '0';
            if (m < 1 || m > NUM_COUNT || !s_numbers.e[m - 1].digits[0]) at_send("ERROR");
            else
            {
                at_send("OK");
                s_mem = m - 1;
                post_ev(EV_REDIAL);
            }
            return 1;
        }
        for (; size && *p != ';' && *p != '\r'; p++, size--)
            if (((*p >= '0' && *p <= '9') || *p == '*' || *p == '#' || (*p == '+' && !n)) && n < (int)sizeof(s_number) - 1) s_number[n++] = *p;
        s_number[n] = 0;
        at_send(n ? "OK" : "ERROR");
        if (n) post_ev(EV_DIAL);
        return 1;
    }
    if (is_cmd(p, size, "AT+BLDN"))
    {
        at_send(s_numbers.e[0].digits[0] ? "OK" : "ERROR");
        if (s_numbers.e[0].digits[0]) op_redial();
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
        {
            char b[64];
            snprintf(b, sizeof(b), "+CLCC: 1,%s,0,0%s%s%s", s_call == PH_CALL_ACTIVE ? "1,0" : s_call == PH_CALL_INCOMING ? "1,4" : "0,2",
                     s_caller[0] ? ",\"" : "", s_caller, s_caller[0] ? s_caller[0] == '+' ? "\",145" : "\",129" : "");
            at_send(b);
        }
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
            cid_run(false);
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
    if (ev & (EV_DIAL | EV_REDIAL))
    {
        char shown[sizeof(s_number)], line[sizeof(s_number)];
        strcpy(shown, ev & EV_REDIAL ? s_numbers.e[s_mem].digits : s_number);
        if (numbers_line(&s_numbers, shown, line, sizeof(line)) && ph_dial(&s_fsm, line))
        {
            strncpy(s_caller, shown, CID_MAX);              /* the headset may ask which number it is */
            remember(shown, false);
        }
        else if (s_linked) at_send("+CIEV: 3,0");
    }
    if (key) ph_dtmf(&s_fsm, key);
}

static void enter_usb_flash_mode(void);

/* USB plugged in while the button is held for 1 s more: flash mode */
static void flash_key(bool key, bool usb)
{
    static bool old_usb = true;
    static uint32_t t;
    if (!key || !usb) t = 0;
    else if (t || !old_usb) t += 10;
    old_usb = usb;
    if (t >= 1000)
    {
        op_hook(false);
        enter_usb_flash_mode();
    }
}

static void every_10ms(uint32_t ms)
{
    static uint32_t bat_ms;
    uint32_t edges;
    bool key = !gpio_read(PIN_KEY), low_flash = s_bat.low && s_led == PH_LED_OFF && (ms % 4000 < 80 || (ms % 4000 >= 240 && ms % 4000 < 320));
    int t = b7_voice_tone();
    local_irq_disable();
    edges = s_edges;
    s_edges = 0;
    local_irq_enable();

    event_step();
    link_step();
    search_step();
    flash_key(key, get_charge_online_flag());
    if ((bat_ms += 10) >= 1000)
    {
        bat_ms = 0;
        battery_second();
    }
    cid_step();
    ph_tick(&s_fsm, edges, key);
    ph_line_tone(&s_fsm, t == LD_TONE_BUSY, t == LD_TONE_CONTINUOUS, 10);

    if (s_active_ms < 60000) s_active_ms += 10;
    if (s_linked && s_call == PH_CALL_INCOMING && (s_ring_ms += 10) >= 3000)
    {
        s_ring_ms = 0;
        at_send("RING");
        send_clip();
    }
    if (s_linked && s_call == PH_CALL_ACTIVE && s_active_ms == 200) at_send("+CIEV: 3,0");     /* call set-up is finished */

    gpio_write(PIN_LED, low_flash || s_led == PH_LED_ON || (s_led == PH_LED_SLOW && ms % 2000 < 100) || (s_led == PH_LED_FAST && ms % 250 < 125));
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
    gpio_set_hd(PIN_VOICE_SUPPLY, 1);
    gpio_direction_output(PIN_VOICE_SUPPLY, 0);
    gpio_direction_output(PIN_CID_SUPPLY, 0);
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
__attribute__((noinline)) static void enter_usb_flash_mode(void)
{
    local_irq_disable();
    ram_protect_close();
    hw_mmu_disable();
    nvram_set_boot_state(2);
    JL_CLOCK->PWR_CON |= (1 << 4);
    while (1);
}

/* Before Bluetooth starts: wait until the button is free and the battery has enough energy.
   A short flash every second shows that the board waits. An empty battery without USB: switches off after 10 s. */
static void wait_for_start(void)
{
    uint32_t ms = 0, held = 0;
    bool key, usb;
    do
    {
        clr_wdt();
        os_time_dly(1);                     /* 10 ms */
        ms += 10;
        key = !gpio_read(PIN_KEY);
        usb = get_charge_online_flag();
        held = key && usb ? held + 10 : 0;
        if (held >= 1000) enter_usb_flash_mode();
        if (ms % 1000 == 0) battery_second();
        gpio_write(PIN_LED, ms % 1000 < 50);
    } while (key || !bat_can_start(&s_bat));
    gpio_write(PIN_LED, 0);
}

void b7_app_main(void)
{
    int msg[32];
    uint32_t done = 0;

    pins_init();
    bat_init(&s_bat, &s_bat_ops);
    battery_second();
    wait_for_start();
    syscfg_read(CFG_NUMBERS, &s_numbers, sizeof(s_numbers));
    numbers_check(&s_numbers);
    ph_init(&s_fsm, &s_ops);
    s_fsm.cid_wait = CID_ENABLE ? CID_WAIT_MS : 0;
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
