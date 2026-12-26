/* Stand-in for the Infineon SDK, so that src/chip/bt.c and main.c run on a PC with simulated watches (sim.c). Only what these two files use. */
#ifndef SDK_H
#define SDK_H
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
typedef int wiced_result_t;
typedef int wiced_bt_dev_status_t;
typedef int wiced_bool_t;
typedef uint8_t BD_ADDR[6];
typedef uint8_t wiced_bt_dev_class_t[3];
enum { WICED_TRUE = 1, WICED_FALSE = 0, WICED_SUCCESS = 0, WICED_BT_SUCCESS = 0, WICED_BT_PENDING = 8001, WICED_BT_ERROR = 8002 };
#define WICED_NVRAM_VSID_START 0x200
uint16_t wiced_hal_write_nvram(uint16_t id, uint16_t n, uint8_t *p, wiced_result_t *r);
uint16_t wiced_hal_read_nvram(uint16_t id, uint16_t n, uint8_t *p, wiced_result_t *r);
void wiced_hal_delete_nvram(uint16_t id, wiced_result_t *r);
void *wiced_bt_get_buffer(uint16_t n);
void wiced_bt_free_buffer(void *p);
/* RFCOMM */
typedef int wiced_bt_rfcomm_result_t;
enum { WICED_BT_RFCOMM_SUCCESS = 0, WICED_BT_RFCOMM_CLOSED = 19 };
typedef void (wiced_bt_port_mgmt_cback_t)(wiced_bt_rfcomm_result_t code, uint16_t handle);
typedef int (wiced_bt_rfcomm_data_cback_t)(uint16_t h, void *d, uint16_t n);
wiced_bt_rfcomm_result_t wiced_bt_rfcomm_create_connection(uint16_t uuid, uint8_t scn, wiced_bool_t server, uint16_t mtu, uint8_t *a, uint16_t *h, wiced_bt_port_mgmt_cback_t *cb);
wiced_bt_rfcomm_result_t wiced_bt_rfcomm_remove_connection(uint16_t h, wiced_bool_t remove_server);
wiced_bt_rfcomm_result_t wiced_bt_rfcomm_check_connection(uint16_t h, uint8_t *a, uint16_t *cid);
wiced_bt_rfcomm_result_t wiced_bt_rfcomm_set_data_callback(uint16_t h, wiced_bt_rfcomm_data_cback_t *cb);
wiced_bt_rfcomm_result_t wiced_bt_rfcomm_write_data(uint16_t h, char *p, uint16_t n, uint16_t *done);
/* service search */
typedef struct { int x; } wiced_bt_sdp_discovery_db_t;
typedef struct { int x; } wiced_bt_sdp_discovery_record_t;
typedef struct { int num_params; uint32_t params[2]; } wiced_bt_sdp_protocol_elem_t;
typedef struct { uint16_t len; union { uint16_t uuid16; } uu; } wiced_bt_uuid_t;
enum { LEN_UUID_16 = 2, UUID_SERVCLASS_HF_HANDSFREE = 0x111E, UUID_SERVCLASS_AG_HANDSFREE = 0x111F, UUID_PROTOCOL_RFCOMM = 3, ATTR_ID_SERVICE_CLASS_ID_LIST = 1,
       ATTR_ID_PROTOCOL_DESC_LIST = 4, WICED_BT_SDP_SUCCESS = 0, WICED_BT_SDP_DB_FULL = 0xFFF4 };
void wiced_bt_sdp_db_init(uint8_t *p, uint16_t n);
void wiced_bt_sdp_init_discovery_db(wiced_bt_sdp_discovery_db_t *db, uint32_t n, int nu, wiced_bt_uuid_t *u, int na, uint16_t *a);
wiced_bool_t wiced_bt_sdp_service_search_attribute_request(uint8_t *a, wiced_bt_sdp_discovery_db_t *db, void (*cb)(uint16_t));
wiced_bt_sdp_discovery_record_t *wiced_bt_sdp_find_service_uuid_in_db(wiced_bt_sdp_discovery_db_t *db, wiced_bt_uuid_t *u, wiced_bt_sdp_discovery_record_t *s);
wiced_bool_t wiced_bt_sdp_find_protocol_list_elem_in_rec(wiced_bt_sdp_discovery_record_t *r, uint16_t id, wiced_bt_sdp_protocol_elem_t *e);
/* links */
enum { HCI_ENABLE_ROLE_SWITCH = 1, HCI_ENABLE_SNIFF_MODE = 4, HCI_ROLE_CENTRAL = 0, BTM_CONNECTABLE = 1, BTM_NON_CONNECTABLE = 0, BTM_GENERAL_DISCOVERABLE = 2, BTM_NON_DISCOVERABLE = 0 };
void wiced_bt_set_pairable_mode(uint8_t a, uint8_t b);
wiced_result_t wiced_bt_dev_set_connectability(uint8_t m, uint16_t w, uint16_t i);
wiced_result_t wiced_bt_dev_set_discoverability(uint8_t m, uint16_t w, uint16_t i);
wiced_result_t wiced_bt_dev_set_link_policy(uint8_t *a, uint16_t *p);
wiced_result_t wiced_bt_dev_switch_role(uint8_t *a, uint8_t r, void *cb);
uint8_t wiced_bt_l2cap_set_desire_role(uint8_t r);
wiced_result_t wiced_bt_dev_set_sniff_mode(uint8_t *a, uint16_t mn, uint16_t mx, uint16_t at, uint16_t to);
wiced_result_t wiced_bt_dev_cancel_sniff_mode(uint8_t *a);
wiced_result_t wiced_bt_dev_delete_bonded_device(uint8_t *a);
/* search */
#define BTM_INQ_RES_IGNORE_RSSI 0x7f
enum { BTM_GENERAL_INQUIRY = 1, BTM_CLR_INQUIRY_FILTER = 0 };
typedef struct { uint8_t mode, duration, filter_cond_type; } wiced_bt_dev_inq_parms_t;
typedef struct { BD_ADDR remote_bd_addr; wiced_bt_dev_class_t dev_class; int8_t rssi; } wiced_bt_dev_inquiry_scan_result_t;
wiced_result_t wiced_bt_start_inquiry(wiced_bt_dev_inq_parms_t *q, void (*cb)(wiced_bt_dev_inquiry_scan_result_t *, uint8_t *));
wiced_result_t wiced_bt_cancel_inquiry(void);
/* voice link */
enum { WICED_SCO_LINK_ONLY_MASK = 7, WICED_SCO_PKT_TYPES_MASK_HV3 = 4, WICED_SCO_PKT_TYPES_MASK_EV3 = 8, WICED_SCO_PKT_TYPES_MASK_EV4 = 16, WICED_SCO_PKT_TYPES_MASK_EV5 = 32,
       WICED_SCO_PKT_TYPES_MASK_NO_3_EV3 = 0x80, WICED_SCO_PKT_TYPES_MASK_NO_2_EV5 = 0x100, WICED_SCO_PKT_TYPES_MASK_NO_3_EV5 = 0x200, WICED_BT_SCO_CONNECTION_REJECT_RESOURCES = 0xD };
typedef struct { uint16_t max_latency, packet_types; uint8_t retrans_effort; wiced_bool_t use_wbs; } wiced_bt_sco_params_t;
wiced_bt_dev_status_t wiced_bt_sco_create_as_initiator(uint8_t *a, uint16_t *idx, wiced_bt_sco_params_t *p);
wiced_bt_dev_status_t wiced_bt_sco_remove(uint16_t idx);
void wiced_bt_sco_accept_connection(uint16_t idx, uint8_t st, wiced_bt_sco_params_t *p);
/* events */
typedef enum { BTM_ENABLED_EVT, BTM_PAIRING_IO_CAPABILITIES_BR_EDR_REQUEST_EVT, BTM_USER_CONFIRMATION_REQUEST_EVT, BTM_PIN_REQUEST_EVT, BTM_PAIRED_DEVICE_LINK_KEYS_UPDATE_EVT,
               BTM_PAIRED_DEVICE_LINK_KEYS_REQUEST_EVT, BTM_POWER_MANAGEMENT_STATUS_EVT, BTM_SCO_CONNECTED_EVT, BTM_SCO_DISCONNECTED_EVT, BTM_SCO_CONNECTION_REQUEST_EVT, BTM_SCO_CONNECTION_CHANGE_EVT } wiced_bt_management_evt_t;
enum { BTM_IO_CAPABILITIES_NONE = 3, BTM_AUTH_SINGLE_PROFILE_GENERAL_BONDING_NO = 4, WICED_POWER_STATE_SNIFF = 2 };
typedef struct { BD_ADDR bd_addr; struct { uint8_t br_edr_key_type, br_edr_key[16]; } key_data; } wiced_bt_device_link_keys_t;
typedef union
{
    struct { int status; } enabled;
    struct { BD_ADDR bd_addr; uint8_t local_io_cap, auth_req; } pairing_io_capabilities_br_edr_request;
    struct { BD_ADDR bd_addr; } user_confirmation_request;
    struct { BD_ADDR *bd_addr; } pin_request;
    wiced_bt_device_link_keys_t paired_device_link_keys_update, paired_device_link_keys_request;
    struct { uint8_t *bd_addr; uint8_t status; } power_mgmt_notification;
    struct { uint16_t sco_index; } sco_connected, sco_disconnected;
    struct { uint16_t sco_index; BD_ADDR bd_addr; } sco_connection_request;
} wiced_bt_management_evt_data_t;
void wiced_bt_dev_confirm_req_reply(int r, uint8_t *a);
void wiced_bt_dev_pin_code_reply(uint8_t *a, int r, uint8_t n, uint8_t *p);
typedef struct { int x; } wiced_bt_cfg_settings_t, wiced_bt_cfg_buf_pool_t, wiced_bt_audio_config_buffer_t;
wiced_result_t wiced_bt_stack_init(wiced_result_t (*cb)(wiced_bt_management_evt_t, wiced_bt_management_evt_data_t *), const wiced_bt_cfg_settings_t *c, const wiced_bt_cfg_buf_pool_t *p);
static inline int wiced_audio_buffer_initialize(wiced_bt_audio_config_buffer_t b) { (void)b; return 0; }
/* timer */
typedef struct { void (*cb)(uint32_t); uint32_t arg; } wiced_timer_t;
enum { WICED_MILLI_SECONDS_PERIODIC_TIMER = 1 };
void wiced_init_timer(wiced_timer_t *t, void (*cb)(uint32_t), uint32_t arg, int type);
void wiced_start_timer(wiced_timer_t *t, uint32_t ms);
#define APPLICATION_START() void application_start(void)
#endif
