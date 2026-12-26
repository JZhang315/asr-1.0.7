/* Phone-line audio processing. Pure C, no SDK dependency, tested on a PC (see tests/). 8 kHz, 16 bit. */
#ifndef LINE_DSP_H
#define LINE_DSP_H
#include <stdint.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

#define LD_RATE        8000
#define LD_FRAME       80      /* 10 ms */
#ifndef LD_LEC_TAPS
#define LD_LEC_TAPS    512     /* 64 ms: covers the converter delay plus the line echo */
#endif

typedef enum { LD_TONE_NONE = 0, LD_TONE_BUSY, LD_TONE_CONTINUOUS } ld_tone_t;

typedef struct
{
    /* line echo canceller */
    float   w[LD_LEC_TAPS];         /* working filter */
    float   b[LD_LEC_TAPS];         /* learning filter: copied to w only when it is clearly better */
    float   p_near, p_w, p_b;       /* energies of the present 10 ms block */
    int     blk, better;
    int     good, dt_run;           /* 10 ms blocks: used for learning / other person talking */
    float   resid;                  /* normal remaining part of the echo energy */
    bool    learned;                /* the echo path is known */
    float   x[2 * LD_LEC_TAPS];     /* double-written circular history: always contiguous */
    int     pos;
    float   x_energy;
    float   far_env, near_env, err_env;
    float   far_peak[8];            /* peak history for the double-talk detector */
    int     far_peak_i, far_peak_n;
    float   far_peak_cur;
    int     dt_hang;
    float   echo_ratio;             /* learned: loudest echo compared with what we sent */
    float   near_pk;
    float   win_max, min_now, min_old;  /* limit for the echo level, see line_dsp.c */
    int     win_n, min_n;
    float   nlp_gain, out_gain;
    /* DC blockers */
    float   dc_in_x, dc_in_y, dc_out_x, dc_out_y;
    /* tone detector */
    int16_t tb[320];
    int     tn;
    bool    tone_on;
    int     run;                    /* length of the present on/off run, in 40 ms blocks */
    int     last_on, last_off, cycles;
    ld_tone_t tone;
    /* last 40 ms block, for progress.c */
    volatile uint32_t blocks;
    float   blk_db, blk_far_db;     /* dBFS */
    float   far_e;
    /* DTMF generator */
    char    dial[32];
    int     dial_n, dial_i, dial_t;
    float   ph1, ph2;
} line_dsp_t;

void line_dsp_init(line_dsp_t *d);
/* forget the echo path (the delay in front of the canceller has changed) */
void line_dsp_echo_reset(line_dsp_t *d);
/* extra gain line -> headset after echo removal, in dB (with limiter) */
void line_dsp_set_gain(line_dsp_t *d, float db);
/* Line -> headset. near = from the line, far = what was sent to the line. In place on near. */
void line_dsp_from_line(line_dsp_t *d, int16_t *near, const int16_t *far, int n);
/* Headset -> line, in place. Replaced by DTMF digits while dialling. */
void line_dsp_to_line(line_dsp_t *d, int16_t *pcm, int n);
bool line_dsp_dial(line_dsp_t *d, const char *digits);
bool line_dsp_dialling(const line_dsp_t *d);
/* Tone currently recognised on the line; busy is latched until line_dsp_init(). */
ld_tone_t line_dsp_tone(const line_dsp_t *d);

#ifdef __cplusplus
}
#endif
#endif
