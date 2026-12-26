/* BTstack settings that are the same on the board and in the PC simulation */
#ifndef BTSTACK_CONFIG_COMMON_H
#define BTSTACK_CONFIG_COMMON_H
#include "b7_config.h"

#define ENABLE_CLASSIC
#define ENABLE_HFP_WIDE_BAND_SPEECH
#define ENABLE_SCO_OVER_HCI
#define ENABLE_LOG_ERROR
#define ENABLE_PRINTF_HEXDUMP

#define HCI_ACL_PAYLOAD_SIZE            1021
#define MAX_NR_HCI_CONNECTIONS          (MAX_B7 + 3)        /* + voice link, + one that is being paired, + one that is refused */
#define MAX_NR_HFP_CONNECTIONS          (MAX_B7 + 1)
#define MAX_NR_L2CAP_SERVICES           3
#define MAX_NR_L2CAP_CHANNELS           (2 * MAX_B7 + 4)    /* RFCOMM and SDP for every watch */
#define MAX_NR_RFCOMM_MULTIPLEXERS      (MAX_B7 + 1)
#define MAX_NR_RFCOMM_SERVICES          1
#define MAX_NR_RFCOMM_CHANNELS          (MAX_B7 + 1)
#define MAX_NR_SERVICE_RECORD_ITEMS     2
#define MAX_NR_BTSTACK_LINK_KEY_DB_MEMORY_ENTRIES 0
#define NVM_NUM_LINK_KEYS               (MAX_B7 + 2)
#endif
