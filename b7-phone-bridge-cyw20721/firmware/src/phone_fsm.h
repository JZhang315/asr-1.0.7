/* Call logic of the telephone line. Pure C, tested on a PC. Which watch gets the call is decided in watches.c. */
#ifndef PHONE_FSM_H
#define PHONE_FSM_H
#include <stdint.h>
#include <stdbool.h>

typedef enum { PH_IDLE, PH_RINGING, PH_ACTIVE, PH_RELEASE } ph_state_t;
typedef enum { PH_LED_OFF, PH_LED_ON, PH_LED_SLOW, PH_LED_FAST } ph_led_t;
typedef enum
{
    PH_CALL_NONE,
    PH_CALL_INCOMING,
    PH_CALL_DIALING,        /* number is being dialled, or nothing heard yet */
    PH_CALL_ALERTING,       /* the telephone of the called person rings */
    PH_CALL_ACTIVE
} ph_call_t;

typedef struct
{
    void (*hook)(bool off_hook);        /* true = take the line */
    void (*call)(ph_call_t c);          /* tell the watches */
    void (*audio)(bool on);             /* open / close the voice link */
    void (*dial)(const char *digits);   /* send DTMF on the line */
    void (*pair)(void);                 /* add a watch */
    void (*clear)(void);                /* forget all watches */
    void (*led)(ph_led_t l);
    void (*off)(void);                  /* button held long: switch the board off */
} ph_ops_t;

typedef struct
{
    const ph_ops_t *op;
    ph_state_t st;
    ph_call_t call;         /* what the watches were told */
    bool     bt, audio, pairing;
    uint32_t t_state;       /* ms in this state */
    uint32_t t_edge_win;    /* ring frequency window */
    uint16_t edges;
    uint8_t  good;          /* windows with a valid ring frequency */
    uint32_t t_quiet;       /* ms since the last valid ring window */
    uint32_t t_audio_retry;
    uint32_t t_noaudio;
    uint32_t t_key;
    bool     key, key_long, key_off, key_pairing;
    char     number[32];    /* waiting to be dialled */
    uint32_t t_dial;
    bool     dialtone;
    uint32_t t_tone;
    ph_led_t led;
} phone_fsm_t;

void ph_init(phone_fsm_t *f, const ph_ops_t *op);
/* Call every 10 ms. ring_edges = falling edges on the ring detector since the last call. */
void ph_tick(phone_fsm_t *f, uint16_t ring_edges, bool key_down);
void ph_headset(phone_fsm_t *f, bool connected);    /* a watch that can take a call / the watch that has the call */
void ph_audio(phone_fsm_t *f, bool up);
void ph_answer(phone_fsm_t *f);
void ph_hangup(phone_fsm_t *f);
bool ph_dial(phone_fsm_t *f, const char *number);   /* false = cannot dial now */
void ph_dtmf(phone_fsm_t *f, char key);
void ph_dialtone(phone_fsm_t *f);                   /* dial tone heard: the number can be dialled at once */
void ph_ringback(phone_fsm_t *f);                   /* the other telephone rings */
void ph_answered(phone_fsm_t *f);                   /* the called person has answered */
void ph_line_tone(phone_fsm_t *f, bool busy, bool continuous, uint32_t ms);
void ph_pairing(phone_fsm_t *f, bool on);
#endif
