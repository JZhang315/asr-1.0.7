/* Settings and memory of the Bluetooth library */
#include "sdk.h"
#include "chip.h"

const wiced_bt_cfg_settings_t bt_cfg =
{
    .device_name = (uint8_t *)DEVICE_NAME,
    .device_class = {0x40, 0x02, 0x0C},                 /* telephony, smart phone: the watches expect this from a gateway */
    .security_requirement_mask = BTM_SEC_IN_AUTHENTICATE | BTM_SEC_OUT_AUTHENTICATE | BTM_SEC_ENCRYPT,
    .max_simultaneous_links = MAX_B7 + 1,               /* one more: a new watch can come while all others are connected */
    .br_edr_scan_cfg =
    {
        .inquiry_scan_type = BTM_SCAN_TYPE_STANDARD,
        .inquiry_scan_interval = WICED_BT_CFG_DEFAULT_INQUIRY_SCAN_INTERVAL,
        .inquiry_scan_window = WICED_BT_CFG_DEFAULT_INQUIRY_SCAN_WINDOW,
        .page_scan_type = BTM_SCAN_TYPE_STANDARD,
        .page_scan_interval = WICED_BT_CFG_DEFAULT_PAGE_SCAN_INTERVAL,
        .page_scan_window = WICED_BT_CFG_DEFAULT_PAGE_SCAN_WINDOW
    },
    .ble_scan_cfg = {.scan_mode = BTM_BLE_SCAN_MODE_PASSIVE, .high_duty_scan_interval = 96, .high_duty_scan_window = 48, .low_duty_scan_interval = 2048, .low_duty_scan_window = 48,
        .high_duty_conn_scan_interval = 96, .high_duty_conn_scan_window = 48, .low_duty_conn_scan_interval = 2048, .low_duty_conn_scan_window = 48,
        .conn_min_interval = WICED_BT_CFG_DEFAULT_CONN_MIN_INTERVAL, .conn_max_interval = WICED_BT_CFG_DEFAULT_CONN_MAX_INTERVAL,
        .conn_latency = WICED_BT_CFG_DEFAULT_CONN_LATENCY, .conn_supervision_timeout = WICED_BT_CFG_DEFAULT_CONN_SUPERVISION_TIMEOUT},
    .ble_advert_cfg = {.channel_map = BTM_BLE_ADVERT_CHNL_37 | BTM_BLE_ADVERT_CHNL_38 | BTM_BLE_ADVERT_CHNL_39},      /* Low Energy is not used */
    .gatt_cfg = {.appearance = APPEARANCE_GENERIC_TAG, .client_max_links = 1, .server_max_links = 1, .max_attr_len = 64, .max_mtu_size = 69},
    .rfcomm_cfg = {.max_links = MAX_B7 + 1, .max_ports = 7},
    .l2cap_application = {0},
    .avdt_cfg = {.max_links = 1, .max_seps = 1},
    .avrc_cfg = {.roles = 1, .max_links = 1},
    .addr_resolution_db_size = 1,
    .max_number_of_buffer_pools = 6,
    .rpa_refresh_timeout = WICED_BT_CFG_DEFAULT_RANDOM_ADDRESS_NEVER_CHANGE,
};

const wiced_bt_cfg_buf_pool_t bt_pools[] =              /* size, number */
{
    {64, 32}, {272, 16}, {1056, 10}, {1056, 2},
};

const wiced_bt_audio_config_buffer_t bt_audio_buffers = {.role = WICED_HF_ROLE, .audio_tx_buffer_size = 0, .audio_codec_buffer_size = 0x3400};

const uint8_t bt_sdp[] =                                /* what the watches can read: one service, "hands-free gateway" */
{
    SDP_ATTR_SEQUENCE_1(62),
    SDP_ATTR_SEQUENCE_1(60),
        SDP_ATTR_RECORD_HANDLE(0x10001),
        SDP_ATTR_ID(ATTR_ID_SERVICE_CLASS_ID_LIST),
        SDP_ATTR_SEQUENCE_1(6),
        SDP_ATTR_UUID16(UUID_SERVCLASS_AG_HANDSFREE),
        SDP_ATTR_UUID16(UUID_SERVCLASS_GENERIC_AUDIO),
        SDP_ATTR_RFCOMM_PROTOCOL_DESC_LIST(1),
        SDP_ATTR_PROFILE_DESC_LIST(UUID_SERVCLASS_HF_HANDSFREE, 0x0107),
        SDP_ATTR_UINT1(ATTR_ID_NETWORK, 0x01),                              /* can reject calls */
        SDP_ATTR_UINT2(ATTR_ID_SUPPORTED_FEATURES, USE_MSBC ? 0x0020 : 0),  /* wide voice */
};
const uint16_t bt_sdp_size = sizeof(bt_sdp);
