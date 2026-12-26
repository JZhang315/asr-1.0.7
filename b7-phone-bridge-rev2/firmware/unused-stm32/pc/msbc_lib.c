/* mSBC encoder and decoder of the simulated watch, used from Python */
#include "btstack.h"
#include "classic/hfp_codec.h"
static btstack_sbc_encoder_bluedroid_t ec; static btstack_sbc_decoder_bluedroid_t dc; static hfp_codec_t hc; static const btstack_sbc_decoder_t *d; static int16_t *o; static int on;
static void pcm(int16_t *x, int n, int c, int r, void *u) { (void)c; (void)r; (void)u; memcpy(o + on, x, 2 * n); on += n; }
void w_init(void) { d = btstack_sbc_decoder_bluedroid_init_instance(&dc); d->configure(&dc, SBC_MODE_mSBC, pcm, 0); hfp_codec_init_msbc_with_codec(&hc, btstack_sbc_encoder_bluedroid_init_instance(&ec), &ec); }
int w_decode(const uint8_t *p, int n, int16_t *out) { o = out; on = 0; d->decode_signed_16(&dc, 0, p, n); return on; }
void w_encode(int16_t *in, uint8_t *out60) { hfp_codec_encode_audio_frame(&hc, in); hfp_codec_read_from_stream(&hc, out60, 60); }
int w_bad(void) { return dc.bad_frames_nr; } int w_good(void) { return dc.good_frames_nr; }
uint32_t btstack_run_loop_get_time_ms(void) { return 0; }
