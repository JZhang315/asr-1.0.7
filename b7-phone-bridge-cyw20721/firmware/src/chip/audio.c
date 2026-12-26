/* Voice paths. The voice link of the watch goes over the PCM port to the converter U2. The library "SCO hook" gives every block of
   samples to this file before it is sent:   microphone event = from the line to the watch,   speaker event = from the watch to the line.
   Without a voice link the library "audio record" delivers the line at 8 kHz: caller number, or tones while a call is being set up. */
#include "sdk.h"
#include "chip.h"
#include "pins.h"
#include "voice.h"
#include "b7_config.h"

#define REF     1024                    /* what was sent to the line, for the echo canceller; power of 2 */
#define BLOCK   240

extern wiced_bool_t i2s_aud_record_init(void *callback);
extern wiced_result_t i2s_aud_record_enableI2SAudioRecord(uint8_t enable, uint32_t *rate);

static bool s_codec, s_sco, s_rec;
static volatile int s_rate = 8000;
static int16_t s_ref[REF];
static volatile uint32_t s_w, s_r;
static uint32_t s_wait;
volatile uint32_t g_hook_mic, g_hook_spk, g_rec;        /* counters for the log */

static void ref_put(const int16_t *p, int n)
{
    for (int i = 0; i < n; i++) s_ref[s_w++ % REF] = p ? p[i] : 0;
    if (s_w - s_r > REF / 2) s_r = s_w - REF / 2;
}

static void ref_get(int16_t *p, int n)
{
    for (int i = 0; i < n; i++) p[i] = s_r != s_w ? s_ref[s_r++ % REF] : 0;
}

static void hook(wiced_bt_sco_hook_event_t ev, wiced_bt_sco_hook_event_data_t *d)
{
    static int16_t ref[BLOCK];
    int n = d->mic_samples.sample_count;
    if (ev == WICED_BT_SCO_HOOK_EVT_SPK_INSERTED_ZEROS)
    {
        uint32_t z = d->spk_zeros_inserted.inserted_silence_len.value & 0xFFFF;
        if (z && z <= BLOCK) ref_put(NULL, z);
        return;
    }
    if (n <= 0 || n > BLOCK) return;
    if (ev == WICED_BT_SCO_HOOK_EVT_SPK_SAMPLES)
    {
        if (d->spk_samples.p_output != d->spk_samples.p_input) memcpy(d->spk_samples.p_output, d->spk_samples.p_input, n * 2);
        voice_to_line(d->spk_samples.p_output, n, s_rate);
        ref_put(d->spk_samples.p_output, n);
        g_hook_spk++;
    }
    else if (ev == WICED_BT_SCO_HOOK_EVT_MIC_SAMPLES)
    {
        ref_get(ref, n);
        voice_from_line(d->mic_samples.p_input, ref, d->mic_samples.p_output, n, s_rate);
        g_hook_mic++;
    }
}

static void record(int ev, void *data)
{
    static const int16_t silence[64];
    wiced_bt_audio_record_event_data_ready_t *d = data;
    int16_t mono[64], out[64];
    if (ev != WICED_BT_AUDIO_RECORD_EVT_DATA_READY) return;
    g_rec++;
    for (int i = 0; i + 1 < d->data_len; )              /* left, right, left, ...: the converter sends its one channel on both */
    {
        int k = 0;
        for (; i + 1 < d->data_len && k < 64; i += 2) mono[k++] = d->p_data[i];
        voice_on_hook(mono, k);                         /* does nothing while the line is taken */
        voice_from_line(mono, silence, out, k, 8000);   /* does nothing while the line is free */
    }
}

static void record_set(bool on)
{
    uint32_t rate = 8000;
    if (on == s_rec) return;
    if (i2s_aud_record_enableI2SAudioRecord(on, &rate) == WICED_TRUE && rate == 8000) s_rec = on;
    else if (!on) s_rec = false;
}

void audio_init(void)
{
    static wiced_hal_pcm_config_t pcm = {.mode = WICED_HAL_I2S_MODE, .role = WICED_HAL_PCM_MASTER};
    static wiced_bt_voice_path_setup_t path = {.path = WICED_BT_SCO_OVER_PCM, .p_sco_data_cb = NULL};
    wiced_hal_pcm_select_pads(PIN_PCM_CLK, PIN_PCM_SYNC, PIN_PCM_OUT, PIN_PCM_IN);
    wiced_hal_set_pcm_config(&pcm);
    wiced_bt_sco_setup_voice_path(&path);
    s_codec = codec_init();
    wiced_bt_sco_hook_init(hook);
    i2s_aud_record_init(record);
}

void audio_rate(int hz) { s_rate = hz; }

void audio_sco(bool wanted)
{
    s_sco = wanted;
    s_wait = 0;
    s_r = s_w = 0;
    if (wanted) record_set(false);
}

void audio_tick(void)
{
    if (s_sco || s_rec || !s_codec) return;
    if ((s_wait += 10) >= 200)                          /* after a voice link: give the library time to stop it */
    {
        s_wait = 0;
        record_set(true);
    }
}
