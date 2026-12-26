# PC simulation: the real application and BTstack, see tests/sim
cmake_minimum_required(VERSION 3.22)
project(b7sim C)
include(${CMAKE_CURRENT_SOURCE_DIR}/../btstack_sources.cmake)
set(CMAKE_C_STANDARD 11)
add_executable(b7sim main_pc.c board_pc.c ${APP_SOURCES} ${BT_SOURCES} ${BT}/platform/posix/btstack_run_loop_posix.c ${BT}/platform/posix/btstack_uart_posix.c
  ${BT}/platform/posix/btstack_tlv_posix.c ${BT}/platform/posix/hci_dump_posix_stdout.c ${BT}/src/btstack_slip.c)
target_include_directories(b7sim PRIVATE . ../src ${BT_INCLUDES} ${BT}/platform/posix ${BT}/platform/embedded)
target_compile_options(b7sim PRIVATE -O2 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined)
target_link_options(b7sim PRIVATE -fsanitize=address,undefined)
target_link_libraries(b7sim m)
if(B7_HCI_LOG)
  target_compile_definitions(b7sim PRIVATE B7_HCI_LOG)
endif()
set_source_files_properties(${APP_SOURCES} main_pc.c board_pc.c PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Wno-misleading-indentation")
# mSBC codec for the simulated watches
add_library(msbc SHARED msbc_lib.c ${SBC_ENC} ${SBC_DEC} ${BT}/src/classic/btstack_sbc_bluedroid.c ${BT}/src/classic/btstack_sbc_decoder_bluedroid.c
  ${BT}/src/classic/btstack_sbc_encoder_bluedroid.c ${BT}/src/classic/btstack_sbc_plc.c ${BT}/src/classic/hfp_codec.c ${BT}/src/btstack_util.c ${BT}/src/hci_dump.c)
target_include_directories(msbc PRIVATE . ../src ${BT_INCLUDES})
target_compile_options(msbc PRIVATE -O2 -fPIC)
target_link_libraries(msbc m)
