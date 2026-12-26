/* Pins, battery, light, button, memory. */
#include "sdk.h"
#include "chip.h"
#include "pins.h"

#define NV_SETTINGS     (WICED_NVRAM_VSID_START + 0x10)

/* the start code of the SDK wants these tables; all pins are set in board_init() */
const wiced_platform_gpio_t platform_gpio_pins[] = {{PIN_LED, WICED_GPIO}};
const size_t platform_gpio_pin_count = 0;
const wiced_platform_led_config_t platform_led[1];
const size_t led_count = 0;
const wiced_platform_button_config_t platform_button[1];
const size_t button_count = 0;
const wiced_platform_gpio_config_t platform_gpio[1];
const size_t gpio_count = 0;

static volatile uint16_t s_rings;
static volatile bool s_off;
static uint32_t s_ms;
static bool s_charging;

static void out(wiced_bt_gpio_numbers_t p, bool v) { wiced_hal_gpio_set_pin_output(p, v ? GPIO_PIN_OUTPUT_HIGH : GPIO_PIN_OUTPUT_LOW); }
static void out_pin(wiced_bt_gpio_numbers_t p, bool v)
{
    wiced_hal_gpio_select_function(p, WICED_GPIO);
    wiced_hal_gpio_configure_pin(p, GPIO_OUTPUT_ENABLE | GPIO_PULL_UP_DOWN_NONE, v ? GPIO_PIN_OUTPUT_HIGH : GPIO_PIN_OUTPUT_LOW);
}
static void in_pin(wiced_bt_gpio_numbers_t p, uint16_t cfg)
{
    wiced_hal_gpio_select_function(p, WICED_GPIO);
    wiced_hal_gpio_configure_pin(p, GPIO_INPUT_ENABLE | cfg, GPIO_PIN_OUTPUT_HIGH);
}

static void on_ring(void *data, uint8_t pin)
{
    s_rings++;
    wiced_hal_gpio_clear_pin_interrupt_status(PIN_RING_DET);
}

static void on_wake(void *data, uint8_t pin)            /* button or USB while the board is off */
{
    if (s_off) wiced_hal_wdog_reset_system();
}

static void charge(bool on)                             /* resistor R65 of the charger to ground, or open */
{
    s_charging = on;
    if (on) out_pin(PIN_CHG, false);
    else in_pin(PIN_CHG, GPIO_PULL_UP_DOWN_NONE);
}

void board_init(void)
{
#ifdef B7_LOG
    wiced_hal_puart_init();
    wiced_hal_puart_select_uart_pads(WICED_P39, PIN_LOG_TX, 0, 0);
    wiced_hal_puart_configuration(115200, PARITY_NONE, STOP_BIT_1);
    wiced_set_debug_uart(WICED_ROUTE_DEBUG_TO_PUART);
#endif
    out_pin(PIN_HOOK, false);
    out_pin(PIN_LED, false);
    out_pin(PIN_VA, false);
    out_pin(PIN_VC, true);
    in_pin(PIN_KEY, GPIO_PULL_UP);
    in_pin(PIN_USB_5V, GPIO_PULL_UP_DOWN_NONE);
    charge(false);
    wiced_hal_gpio_select_function(PIN_RING_DET, WICED_GPIO);
    wiced_hal_gpio_register_pin_for_interrupt(PIN_RING_DET, on_ring, NULL);
    wiced_hal_gpio_configure_pin(PIN_RING_DET, GPIO_INPUT_ENABLE | GPIO_PULL_UP_DOWN_NONE | GPIO_EN_INT_FALLING_EDGE, GPIO_PIN_OUTPUT_HIGH);
    wiced_hal_adc_init();
}

void board_hook(bool off_hook)
{
    out(PIN_VC, !off_hook);
    out(PIN_VA, off_hook);
    out(PIN_HOOK, off_hook);
}

void board_led(bool on)
{
    static bool old;
    if (on != old) out(PIN_LED, on);
    old = on;
}

void board_read(bridge_in_t *in)
{
    static uint16_t seen;
    uint16_t r = s_rings;
    in->ring_edges = r - seen;
    seen = r;
    in->key = !wiced_hal_gpio_get_pin_input_status(PIN_KEY);
    in->usb = wiced_hal_gpio_get_pin_input_status(PIN_USB_5V);
    in->polarity = false;                               /* this board does not measure it: the tones decide */
    in->battery_mv = 0;
    if ((s_ms += 10) >= 1000)
    {
        uint32_t mv = wiced_hal_adc_read_voltage(ADC_BATTERY) * 2;
        mv += mv / 21;                                  /* load of the converter (500 k) on the divider 47 k / 47 k */
        s_ms = 0;
        in->battery_mv = mv;
        if (!in->usb || mv >= CHARGE_STOP_MV) { if (s_charging) charge(false); }
        else if (mv < CHARGE_START_MV && !s_charging) charge(true);
    }
}

void board_load(bridge_saved_t *s)
{
    wiced_result_t r;
    memset(s, 0, sizeof(*s));
    if (wiced_hal_read_nvram(NV_SETTINGS, sizeof(*s), (uint8_t *)s, &r) != sizeof(*s) || r != WICED_SUCCESS) memset(s, 0, sizeof(*s));
}

void board_save(const bridge_saved_t *s)
{
    wiced_result_t r;
    wiced_hal_write_nvram(NV_SETTINGS, sizeof(*s), (uint8_t *)s, &r);
}

static uint32_t may_sleep(wiced_sleep_poll_type_t type)
{
    if (type == WICED_SLEEP_POLL_TIME_TO_SLEEP) return s_off ? WICED_SLEEP_MAX_TIME_TO_SLEEP : 0;
    return s_off ? WICED_SLEEP_ALLOWED_WITH_SHUTDOWN : WICED_SLEEP_NOT_ALLOWED;
}

void board_off(void)
{
    static wiced_sleep_config_t cfg = {.sleep_mode = WICED_SLEEP_MODE_NO_TRANSPORT, .host_wake_mode = WICED_SLEEP_WAKE_ACTIVE_LOW, .device_wake_mode = WICED_SLEEP_WAKE_ACTIVE_LOW, .device_wake_source = WICED_SLEEP_WAKE_SOURCE_GPIO, .device_wake_gpio_num = PIN_KEY, .sleep_permit_handler = may_sleep};
    LOG("off\n");
    board_hook(false);
    board_led(false);
    out(PIN_VC, false);
    charge(false);
    bt_down();
    wiced_hal_gpio_configure_pin(PIN_RING_DET, GPIO_INPUT_ENABLE | GPIO_PULL_UP_DOWN_NONE, GPIO_PIN_OUTPUT_HIGH);
    wiced_hal_gpio_register_pin_for_interrupt(PIN_KEY, on_wake, NULL);
    wiced_hal_gpio_configure_pin(PIN_KEY, GPIO_INPUT_ENABLE | GPIO_PULL_UP | GPIO_EN_INT_FALLING_EDGE, GPIO_PIN_OUTPUT_HIGH);
    wiced_hal_gpio_register_pin_for_interrupt(PIN_USB_5V, on_wake, NULL);
    wiced_hal_gpio_configure_pin(PIN_USB_5V, GPIO_INPUT_ENABLE | GPIO_PULL_UP_DOWN_NONE | GPIO_EN_INT_RISING_EDGE, GPIO_PIN_OUTPUT_HIGH);
    s_off = true;
    wiced_sleep_configure(&cfg);
}

/* The serial cable holds CTS low: after this reset the chip waits for a new program. Without a cable the program simply starts again. */
void board_flash_mode(void) { wiced_hal_wdog_reset_system(); }
