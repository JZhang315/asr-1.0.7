/* Voice path. The SDK calls these two functions with 8 kHz, 16-bit, mono samples:
   b7_voice_to_line()   from the "audio_dec" task: headset -> line, just before the DAC
   b7_voice_from_line() from the "aec" task: line (ADC) -> headset; ref = what the DAC played */
#include "b7_audio.h"
#include "b7_config.h"
#include "line_dsp.h"
#include <string.h>

static line_dsp_t s_dsp;
static volatile bool s_on;
static char s_req[32];
static volatile bool s_req_new;

void b7_voice_start(void)
{
    s_on = false;
    line_dsp_init(&s_dsp);
    line_dsp_set_gain(&s_dsp, LINE_RX_DIG_DB);
    s_on = true;
}

void b7_voice_stop(void) { s_on = false; }

void b7_voice_dial(const char *digits)
{
    s_req_new = false;
    strncpy(s_req, digits, sizeof(s_req) - 1);
    s_req_new = true;
}

int b7_voice_tone(void) { return s_on ? (int)line_dsp_tone(&s_dsp) : LD_TONE_NONE; }

void b7_voice_to_line(int16_t *pcm, int n)
{
    if (!s_on) return;
    if (s_req_new && !line_dsp_dialling(&s_dsp))
    {
        line_dsp_dial(&s_dsp, s_req);
        s_req_new = false;
    }
    line_dsp_to_line(&s_dsp, pcm, n);
}

void b7_voice_from_line(const int16_t *in, const int16_t *ref, int16_t *out, int n)
{
    memcpy(out, in, n * sizeof(*out));
    if (s_on) line_dsp_from_line(&s_dsp, out, ref, n);
}
