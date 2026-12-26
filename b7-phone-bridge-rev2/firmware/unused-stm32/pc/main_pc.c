/* The real application and the real BTstack on a PC. The Bluetooth chip and the watches are simulated by tests/sim (Bumble),
   the telephone line by board_pc.c. Usage: b7sim <tty of the simulated chip> <storage file> */
#include "btstack.h"
#include "btstack_run_loop_posix.h"
#include "btstack_uart.h"
#include "btstack_tlv_posix.h"
#include "classic/btstack_link_key_db_tlv.h"
#include "hci_transport_h4.h"
#include "hci_dump_posix_stdout.h"
#include "app.h"
#include <stdio.h>
void board_pc_start(void);
int main(int argc, char **argv)
{
    static hci_transport_config_uart_t cfg = {.type = HCI_TRANSPORT_CONFIG_UART, .baudrate_init = 115200, .flowcontrol = BTSTACK_UART_FLOWCONTROL_ON};
    static btstack_tlv_posix_t ctx;
    const btstack_tlv_t *tlv;
    if (argc < 3) return 2;
    setvbuf(stdout, NULL, _IOLBF, 0);
    btstack_memory_init();
    btstack_run_loop_init(btstack_run_loop_posix_get_instance());
#ifdef B7_HCI_LOG
    hci_dump_init(hci_dump_posix_stdout_get_instance());
#endif
    cfg.device_name = argv[1];
    hci_init(hci_transport_h4_instance_for_uart(btstack_uart_posix_instance()), &cfg);
    tlv = btstack_tlv_posix_init_instance(&ctx, argv[2]);
    btstack_tlv_set_instance(tlv, &ctx);
    hci_set_link_key_db(btstack_link_key_db_tlv_get_instance(tlv, &ctx));
    board_pc_start();
    app_init();
    btstack_run_loop_execute();
    return 0;
}
