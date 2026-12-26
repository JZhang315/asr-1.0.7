/* BTstack settings for the PC simulation */
#ifndef BTSTACK_CONFIG_H
#define BTSTACK_CONFIG_H
#include "btstack_config_common.h"
#define HAVE_ASSERT
#define HAVE_POSIX_FILE_IO
#define HAVE_POSIX_TIME
#ifdef B7_HCI_LOG
#define ENABLE_LOG_INFO
#endif
#endif
