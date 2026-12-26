/* What the application needs from the hardware. target/board.c = STM32H523, pc/board_pc.c = simulation for tests. */
#ifndef BOARD_H
#define BOARD_H
#include <stdint.h>
#include <stdbool.h>

void     board_hook(bool off_hook);     /* HOOK, and the supply VA of the voice amplifier */
void     board_led(bool on);
bool     board_key(void);               /* button pressed */
bool     board_usb(void);               /* USB 5 V present */
bool     board_polarity(void);          /* POL_DET, only valid off-hook */
uint32_t board_ring_edges(void);        /* falling edges of RING_DET since the last call */
uint32_t board_battery_mv(void);        /* one measurement, 0 = not possible */
void     board_audio_trim(float ppm);   /* sample clock correction */
void     board_alive(void);             /* watchdog: the main loop works */
void     board_off(void);               /* lowest power until the button or USB is used; does not return */
void     board_reset(void);             /* also used for the USB flash mode: the ROM starts it if the button is held during reset */
#endif
