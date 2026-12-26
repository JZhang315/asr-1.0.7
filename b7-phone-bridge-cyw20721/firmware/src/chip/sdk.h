/* All headers of the Infineon SDK in one place. The SDK forbids the type bool (a macro makes it an error); our code uses it, so it is given back here. */
#ifndef SDK_H
#define SDK_H
#include <stdbool.h>
#undef bool
#undef true
#undef false
#include <string.h>
#include "wiced.h"
#include "wiced_rtos.h"
#include "wiced_timer.h"
#include "wiced_memory.h"
#include "wiced_sleep.h"
#include "wiced_platform.h"
#include "sparcommon.h"
#include "wiced_bt_dev.h"
#include "wiced_bt_stack.h"
#include "wiced_bt_cfg.h"
#include "wiced_bt_audio.h"
#include "wiced_bt_gatt.h"
#include "wiced_bt_l2c.h"
#include "wiced_bt_rfcomm.h"
#include "wiced_bt_sdp.h"
#include "wiced_bt_sco.h"
#include "wiced_bt_sco_hook.h"
#include "wiced_bt_audio_record.h"
#include "wiced_bt_trace.h"
#include "wiced_hal_adc.h"
#include "wiced_hal_gpio.h"
#include "wiced_hal_i2c.h"
#include "wiced_hal_nvram.h"
#include "wiced_hal_pcm.h"
#include "wiced_hal_puart.h"
#include "wiced_hal_wdog.h"
#undef bool
#undef true
#undef false
#define bool    _Bool
#define true    1
#define false   0
#endif
