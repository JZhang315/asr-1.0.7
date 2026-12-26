# BTstack files used by the board and by the PC simulation
set(BT ${CMAKE_CURRENT_LIST_DIR}/dev-env/btstack)
set(BT_SOURCES
  ${BT}/src/ad_parser.c ${BT}/src/btstack_audio.c ${BT}/src/btstack_linked_list.c ${BT}/src/btstack_memory.c ${BT}/src/btstack_memory_pool.c
  ${BT}/src/btstack_run_loop.c ${BT}/src/btstack_tlv.c ${BT}/src/btstack_util.c ${BT}/src/hci.c ${BT}/src/hci_cmd.c ${BT}/src/hci_dump.c
  ${BT}/src/hci_event.c ${BT}/src/hci_event_builder.c ${BT}/src/hci_transport_h4.c ${BT}/src/l2cap.c ${BT}/src/l2cap_signaling.c ${BT}/src/btstack_ring_buffer.c
  ${BT}/src/classic/btstack_cvsd_plc.c ${BT}/src/classic/btstack_link_key_db_tlv.c ${BT}/src/classic/btstack_sbc_bluedroid.c
  ${BT}/src/classic/btstack_sbc_decoder_bluedroid.c ${BT}/src/classic/btstack_sbc_encoder_bluedroid.c ${BT}/src/classic/btstack_sbc_plc.c
  ${BT}/src/classic/hfp.c ${BT}/src/classic/hfp_ag.c ${BT}/src/classic/hfp_codec.c ${BT}/src/classic/hfp_gsm_model.c ${BT}/src/classic/rfcomm.c
  ${BT}/src/classic/sdp_client.c ${BT}/src/classic/sdp_client_rfcomm.c ${BT}/src/classic/sdp_server.c ${BT}/src/classic/sdp_util.c)
file(GLOB SBC_ENC ${BT}/3rd-party/bluedroid/encoder/srce/*.c)
file(GLOB SBC_DEC ${BT}/3rd-party/bluedroid/decoder/srce/*.c)
list(APPEND BT_SOURCES ${SBC_ENC} ${SBC_DEC})
set(BT_INCLUDES ${BT}/src ${BT}/3rd-party/yxml ${BT}/3rd-party/bluedroid/encoder/include ${BT}/3rd-party/bluedroid/decoder/include)
set(APP_SOURCES app.c bt.c audio.c rate.c line_dsp.c caller_id.c progress.c phone_fsm.c watches.c battery.c)
list(TRANSFORM APP_SOURCES PREPEND ${CMAKE_CURRENT_LIST_DIR}/src/)
