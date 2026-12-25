/* Connects the SDK's call audio to line_dsp and to the analog pins (DACP/DACN -> line, line -> ADCP). */
#include <rtthread.h>
#include <string.h>
#include "bts2_app_inc.h"
#include "audio_server.h"
#include "audioproc.h"
#include "line_dsp.h"
#include "app_config.h"
#include "audio_glue.h"

#define DBG_TAG "line"
#define DBG_LVL DBG_INFO
#include <rtdbg.h>

#define FRAME_B (LD_FRAME * 2)

int8_t g_adc_volume = LINE_RX_GAIN_DB;              /* overrides the weak SDK default */
uint8_t get_eq_config(audio_type_t type)            /* flat response for the phone line */
{
    (void)type;
    return 0;
}

static line_dsp_t    s_dsp;
static audio_client_t s_client;
static volatile bool s_open;
static uint8_t       s_far_pool[FRAME_B * 8], s_down_pool[FRAME_B * 6], s_up_pool[FRAME_B * 4];
static struct rt_ringbuffer s_far, s_down, s_up;
static char          s_dial[32];
static volatile bool s_dial_req;

/* ---- open / close the voice link: use the codec pins, never the SDK's "HFP device" ---- */

void __wrap_hfp_ag_audio_opt(BTS2S_HF_AUDIO_INFO *msg, BOOL on)
{
    if (on && !s_client)
    {
        audio_parameter_t p = {0};
        if (msg->air_mode != 2)     /* codec negotiation is off, so this must be CVSD */
        {
            LOG_E("unexpected air mode %d", msg->air_mode);
            return;
        }
        p.codec = msg->air_mode;
        p.tsco = msg->tx_intvl;
        p.read_channnel_num = p.write_channnel_num = 1;
        p.read_bits_per_sample = p.write_bits_per_sample = 16;
        p.read_samplerate = p.write_samplerate = LD_RATE;
        p.is_need_3a = 1;
        audio_server_select_private_audio_device(AUDIO_TYPE_BT_VOICE, AUDIO_DEVICE_SPEAKER);
        audio_server_set_private_volume(AUDIO_TYPE_BT_VOICE, LINE_TX_VOLUME);
        s_client = audio_open(AUDIO_TYPE_BT_VOICE, AUDIO_TXRX, &p, RT_NULL, RT_NULL);
        LOG_I("voice open %p", s_client);
    }
    else if (!on && s_client)
    {
        audio_close(s_client);
        s_client = RT_NULL;
        LOG_I("voice closed");
    }
}

/* ---- voice processing hooks, called by the SDK audio server ---- */

void __wrap_audio_3a_open(audio_3a_input_t *in)
{
    if (s_open) return;
    line_dsp_init(&s_dsp);
    line_dsp_set_gain(&s_dsp, LINE_RX_DIG_DB);
    rt_ringbuffer_init(&s_far, s_far_pool, sizeof(s_far_pool));
    rt_ringbuffer_init(&s_down, s_down_pool, sizeof(s_down_pool));
    rt_ringbuffer_init(&s_up, s_up_pool, sizeof(s_up_pool));
    s_dial_req = false;
    s_open = true;
    if (in->is_bt_voice) bt_voice_open(in->samplerate);
}

void __wrap_audio_3a_close(void)
{
    if (!s_open) return;
    s_open = false;
    bt_voice_close();
}

/* what is being sent to the line now: reference for the echo canceller */
void __wrap_audio_3a_far_put(uint8_t *pcm, uint16_t size)
{
    if (s_open) rt_ringbuffer_put(&s_far, pcm, size);
}

uint8_t __wrap_audio_3a_dnlink_buf_is_full(uint16_t size)
{
    return rt_ringbuffer_space_len(&s_down) <= size;
}

/* headset -> line */
void __wrap_audio_3a_downlink(uint8_t *pcm, uint16_t size)
{
    int16_t f[LD_FRAME];
    if (!s_open) return;
    rt_ringbuffer_put(&s_down, pcm, size);
    while (rt_ringbuffer_data_len(&s_down) >= FRAME_B)
    {
        rt_ringbuffer_get(&s_down, (uint8_t *)f, FRAME_B);
        if (s_dial_req && !line_dsp_dialling(&s_dsp))
        {
            line_dsp_dial(&s_dsp, s_dial);
            s_dial_req = false;
        }
        line_dsp_to_line(&s_dsp, f, LD_FRAME);
        speaker_ring_put((uint8_t *)f, FRAME_B);
    }
}

/* line -> headset */
void __wrap_audio_3a_uplink(uint8_t *pcm, uint16_t size, uint8_t mute, uint8_t is_bt)
{
    int16_t far[LD_FRAME];
    uint8_t pkt[120];
    (void)is_bt;
    if (!s_open) return;
    for (uint16_t i = 0; i + FRAME_B <= size; i += FRAME_B)
    {
        if (rt_ringbuffer_data_len(&s_far) >= FRAME_B) rt_ringbuffer_get(&s_far, (uint8_t *)far, FRAME_B);
        else memset(far, 0, sizeof(far));
        line_dsp_from_line(&s_dsp, (int16_t *)(pcm + i), far, LD_FRAME);
        rt_ringbuffer_put(&s_up, pcm + i, FRAME_B);
    }
    while (rt_ringbuffer_data_len(&s_up) >= sizeof(pkt))
    {
        rt_ringbuffer_get(&s_up, pkt, sizeof(pkt));
        if (mute) memset(pkt, 0, sizeof(pkt));
        bt_voice_encode_process(pkt, sizeof(pkt));
    }
}

/* ---- for main.c ---- */

void glue_dial(const char *digits)
{
    if (s_dial_req) return;
    rt_strncpy(s_dial, digits, sizeof(s_dial) - 1);
    s_dial_req = true;
}

int glue_tone(void)
{
    return s_open ? (int)line_dsp_tone(&s_dsp) : LD_TONE_NONE;
}
