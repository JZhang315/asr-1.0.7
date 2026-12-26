/* Voice converter ES8311. Works from the PCM clock (32 clocks per sample), so 8 and 16 kHz need the same settings.
   The register sequence follows Espressif's es8311 driver (Apache-2.0, github.com/espressif/esp-bsp). */
#include "sdk.h"
#include "chip.h"
#include "pins.h"

#define ADDR    0x18        /* CE = low */

static bool wr(uint8_t reg, uint8_t v)
{
    uint8_t b[2] = {reg, v};
    return wiced_hal_i2c_write(b, 2, ADDR) == I2CM_SUCCESS;
}

static int rd(uint8_t reg)
{
    uint8_t v;
    return wiced_hal_i2c_combined_read(&v, 1, &reg, 1, ADDR) == I2CM_SUCCESS ? v : -1;
}

bool codec_init(void)
{
    static const uint8_t setup[][2] =
    {
        {0x00, 0x00}, {0x00, 0x80},     /* power on, slave */
        {0x01, 0xBF},                   /* all clocks on, clock from the pin SCLK */
        {0x02, 0x18},                   /* 32 clocks per sample x 8 = 256 */
        {0x03, 0x10}, {0x04, 0x10},     /* ADC and DAC oversampling */
        {0x05, 0x00}, {0x06, 0x03}, {0x07, 0x00}, {0x08, 0xFF},
        {0x09, 0x0C}, {0x0A, 0x0C},     /* I2S, 16 bit, in and out */
        {0x0D, 0x01}, {0x0E, 0x02}, {0x12, 0x00}, {0x13, 0x10},     /* analog part, amplifier, ADC and DAC on */
        {0x1C, 0x6A},                   /* ADC: no equalizer, remove DC */
        {0x37, 0x08},                   /* DAC: no equalizer */
        {0x14, 0x10 | CODEC_PGA},       /* input MIC1P - MIC1N, amplifier 3 dB per step */
        {0x17, CODEC_ADC_VOLUME}, {0x32, CODEC_DAC_VOLUME},
    };
    wiced_hal_i2c_init();
    wiced_hal_i2c_select_pads(PIN_SCL, PIN_SDA);
    wiced_hal_i2c_set_speed(I2CM_SPEED_100KHZ);
    if (rd(0xFD) != 0x83 || rd(0xFE) != 0x11) { LOG("codec ES8311 not found\n"); return false; }
    wr(0x00, 0x1F);
    wiced_rtos_delay_milliseconds(20, ALLOW_THREAD_TO_SLEEP);
    for (unsigned i = 0; i < sizeof(setup) / sizeof(setup[0]); i++)
        if (!wr(setup[i][0], setup[i][1])) { LOG("codec: register %02x failed\n", setup[i][0]); return false; }
    return true;
}
