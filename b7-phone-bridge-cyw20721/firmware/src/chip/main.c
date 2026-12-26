/* Start, and the 10 ms clock of the whole program. */
#include "sdk.h"
#include "chip.h"

extern const wiced_bt_cfg_settings_t bt_cfg;
extern const wiced_bt_cfg_buf_pool_t bt_pools[];
extern const wiced_bt_audio_config_buffer_t bt_audio_buffers;
extern wiced_result_t bt_event(wiced_bt_management_evt_t ev, wiced_bt_management_evt_data_t *d);
extern volatile uint32_t g_hook_mic, g_hook_spk, g_rec;

static wiced_timer_t s_timer;
static bool s_started;

static const bridge_ops_t s_ops = {board_hook, board_led, board_off, board_flash_mode, board_save, bt_show, bt_ring, bt_reply, bt_voice, bt_pair, bt_forget_all};

static void tick(uint32_t arg)
{
    static uint32_t ms;
    bridge_in_t in;
    board_read(&in);
    bridge_tick(&in);
    if (!s_started)
    {
        if (!bridge_bt_start()) return;
        s_started = true;
        audio_init();
        bt_start();
    }
    audio_tick();
    bt_tick();
    if ((ms += 10) % 10000 == 0)
    {
        bt_battery(bridge_battery_level());
        LOG("blocks: mic %d spk %d rec %d\n", (int)g_hook_mic, (int)g_hook_spk, (int)g_rec);
    }
}

static wiced_result_t on_event(wiced_bt_management_evt_t ev, wiced_bt_management_evt_data_t *d)
{
    if (ev != BTM_ENABLED_EVT) return bt_event(ev, d);
    if (d->enabled.status != WICED_BT_SUCCESS) return WICED_BT_SUCCESS;
    bridge_saved_t saved;
    board_load(&saved);
    bridge_init(&s_ops, &saved);
    wiced_init_timer(&s_timer, tick, 0, WICED_MILLI_SECONDS_PERIODIC_TIMER);
    wiced_start_timer(&s_timer, 10);
    return WICED_BT_SUCCESS;
}

APPLICATION_START()
{
    board_init();
    LOG("B7 phone bridge, 4 watches\n");
    if (wiced_bt_stack_init(on_event, &bt_cfg, bt_pools) != WICED_BT_SUCCESS) return;
    wiced_audio_buffer_initialize(bt_audio_buffers);
}
