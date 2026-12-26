/* Made by tools/gen_pins.py from the circuit. Do not edit. */
#ifndef PINS_H
#define PINS_H
#define PIN_KEY        WICED_P33      /* pin 9: button to ground, needs the pull-up of the chip */
#define PIN_RING_DET   WICED_P02      /* pin 34: low pulses while the telephone rings */
#define PIN_BAT_SENSE  WICED_P16      /* pin 33: battery voltage / 2 */
#define PIN_USB_5V     WICED_P34      /* pin 5: high = USB 5 V present */
#define PIN_LED        WICED_P01      /* pin 4: high = light on */
#define PIN_HOOK       WICED_P15      /* pin 32: high = take the line */
#define PIN_VA         WICED_P25      /* pin 8: supply of the voice amplifier U5 */
#define PIN_VC         WICED_P07      /* pin 37: supply of the caller number amplifier U9 */
#define PIN_CHG        WICED_P17      /* pin 38: low = charge the battery; input = do not charge */
#define PIN_PCM_CLK    WICED_P00      /* pin 3: voice converter U2 */
#define PIN_PCM_SYNC   WICED_P28      /* pin 1 */
#define PIN_PCM_OUT    WICED_P10      /* pin 40: voice to U2 */
#define PIN_PCM_IN     WICED_P29      /* pin 2: voice from U2 */
#define PIN_SCL        WICED_P26      /* pin 7: control of U2 */
#define PIN_SDA        WICED_P38      /* pin 6 */
#define PIN_LOG_TX     WICED_P04      /* pin 35: log output, 115200 baud */
#define ADC_BATTERY    ADC_INPUT_P16
#endif
