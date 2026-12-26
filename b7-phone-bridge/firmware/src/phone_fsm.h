/* Call logic: phone line <-> headset. Pure C, no SDK dependency, tested on a PC. */
#ifndef PHONE_FSM_H
#define PHONE_FSM_H
#include <stdint.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef enum { PH_IDLE, PH_RINGING, PH_ACTIVE, PH_RELEASE } ph_state_t;
typedef enum { PH_LED_OFF, PH_LED_ON, PH_LED_SLOW, PH_LED_FAST } ph_led_t;
typedef enum { PH_CALL_NONE, PH_CALL_INCOMING, PH_CALL_DIALING, PH_CALL_ACTIVE } ph_call_t;

typedef struct
{
    void (*hook)(bool off_hook);        /* true = take the line */
    void (*call)(ph_call_t c);          /* tell the headset */
    void (*audio)(bool on);             /* open / close the voice link */
    void (*dial)(const char *digits);   /* send DTMF on the line */
    void (*pair)(void);                 /* forget the old headset and search */
    void (*led)(ph_led_t l);
    void (*off)(void);                  /* button held long: switch the board off */
    void (*redial)(void);               /* button pressed twice: call the newest number */
} ph_ops_t;

typedef struct
{
    const ph_ops_t *op;
    ph_state_t st;
    bool     bt, audio, pairing;
    uint32_t t_state;       /* ms in this state */
    uint32_t t_edge_win;    /* ring frequency window */
    uint16_t edges;
    uint8_t  good;          /* windows with a valid ring frequency */
    uint32_t t_quiet;       /* ms since the last valid ring window */
    uint32_t t_audio_retry;
    uint32_t t_noaudio;
    uint32_t t_key;
    bool     key, key_long, key_off;
    uint32_t t_second;      /* time left for a second press */
    char     number[32];
    uint32_t dial_delay;
    uint32_t t_tone;
    ph_led_t led;
    uint16_t cid_wait;      /* longest wait for the caller number before the headset rings, 0 = do not wait */
    uint8_t  cid_miss;      /* calls without a number, one after the other */
    bool     caller, told;  /* number is known / headset knows about the call */
} phone_fsm_t;

void ph_init(phone_fsm_t *f, const ph_ops_t *op);
/* Call every 10 ms. ring_edges = falling edges on the ring detector since the last call. */
void ph_tick(phone_fsm_t *f, uint16_t ring_edges, bool key_down);
void ph_headset(phone_fsm_t *f, bool connected);
void ph_audio(phone_fsm_t *f, bool up);
void ph_answer(phone_fsm_t *f);
void ph_hangup(phone_fsm_t *f);
/* Caller number (or "number is hidden") known? Call it before every ph_tick(). */
void ph_caller(phone_fsm_t *f, bool known);
bool ph_dial(phone_fsm_t *f, const char *number);    /* false = cannot dial now */
void ph_dtmf(phone_fsm_t *f, char key);
void ph_line_tone(phone_fsm_t *f, bool busy, bool continuous, uint32_t ms);
void ph_pairing(phone_fsm_t *f, bool on);
#ifdef __cplusplus
}
#endif
#endif
