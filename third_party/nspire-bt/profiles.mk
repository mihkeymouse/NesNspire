# profiles.mk: the Bluetooth profiles' sources and flags, for any build
# that links them (pc/Makefile; gpSP's or the calculator port's Makefile:
# include this, compile $(NBT_SRC) with $(NBT_CFLAGS), and add the port:
# hci transport, run loop, TLV, chipset).
#
#   NBT_ROOT     this worktree (set before including, or derived)
#   BTSTACK      BTstack 1.8.3 (default: ../btstack beside the repo)
#   USBPAD_DIR   nspire-usbpad, for usbpad.h (default: ../nspire-usbpad-pad, else ../nspire-usbpad)
#   NBT_NO_LE=1  Classic only (no LE scan, no BLE pads): -DNSPIRE_BT_NO_LE
#   NBT_LE_SCAN_ONLY=1  LE devices listed by a search, none connected (no
#                BLE pads: no SM, ATT, GATT, HIDS): -DNSPIRE_BT_LE_SCAN_ONLY
#   NBT_NO_AVRCP=1  no AVRCP (the headphones' volume in the samples only,
#                no absolute volume, no play/pause keys): -DNSPIRE_BT_NO_AVRCP

NBT_ROOT   ?= $(patsubst %/,%,$(dir $(lastword $(MAKEFILE_LIST))))
BTSTACK    ?= $(NBT_ROOT)/../btstack
USBPAD_DIR ?= $(if $(wildcard $(NBT_ROOT)/../nspire-usbpad-pad/usbpad.h),$(NBT_ROOT)/../nspire-usbpad-pad,$(NBT_ROOT)/../nspire-usbpad)

NBT_PROFILES := nbt_core.c nbt_hid.c nbt_a2dp.c nbt_pad.c nbt_hidgen.c nbt_audio.c nbt_util.c nbt_sbc.c nbt_attlog.c

# BTstack, by directory
NBT_BT_SRC_CORE := btstack_memory.c btstack_memory_pool.c btstack_linked_list.c btstack_run_loop.c \
    btstack_run_loop_base.c btstack_util.c btstack_tlv.c btstack_crypto.c btstack_hid_parser.c \
    btstack_hid.c ad_parser.c hci_cmd.c hci_dump.c hci_event.c hci_event_builder.c l2cap.c \
    l2cap_signaling.c
NBT_BT_SRC_CLASSIC := sdp_util.c sdp_server.c sdp_client.c btstack_link_key_db_tlv.c hid_host.c \
    a2dp.c a2dp_source.c avdtp.c avdtp_util.c avdtp_source.c avdtp_initiator.c avdtp_acceptor.c \
    avrcp.c avrcp_controller.c avrcp_target.c btstack_sbc_bluedroid.c btstack_sbc_plc.c
# (r19-bt: no att_db.c / att_server.c: nbt_core.c answers the pads' ATT
# requests itself, 14 KB of code less; NBT_ATT_SERVER=1 puts BTstack's back)
NBT_BT_SRC_BLE := sm.c att_dispatch.c gatt_client.c le_device_db_tlv.c
# (2026-12-05) LE Secure Connections' P-256 in software (config/btstack_config.h ENABLE_MICRO_ECC_P256)
NBT_BT_SRC_ECC := $(BTSTACK)/3rd-party/micro-ecc/uECC.c
NBT_BT_SRC_GATT := hids_host.c
NBT_BT_SRC_SBC_ENC := $(notdir $(wildcard $(BTSTACK)/3rd-party/bluedroid/encoder/srce/*.c))
# (the decoder: btstack_sbc_bluedroid.c holds both glues; on the calculator
# --gc-sections drops the decoder, the tests use it)
NBT_BT_SRC_SBC_DEC := $(notdir $(wildcard $(BTSTACK)/3rd-party/bluedroid/decoder/srce/*.c))

NBT_DEFS :=
ifeq ($(NBT_NO_LE),1)
NBT_DEFS += -DNSPIRE_BT_NO_LE
NBT_BT_SRC_BLE :=
NBT_BT_SRC_GATT :=
NBT_BT_SRC_ECC :=
else ifeq ($(NBT_LE_SCAN_ONLY),1)
NBT_DEFS += -DNSPIRE_BT_LE_SCAN_ONLY
NBT_BT_SRC_BLE :=
NBT_BT_SRC_GATT :=
NBT_BT_SRC_ECC :=
endif
# micro-ecc's ARM assembler (uECC_asm_fast: 6 KB, 1.8x faster than its C; uECC_asm_small does not assemble for
# ARMv5's UMULL); its other knobs as BTstack's 3rd-party/micro-ecc/btstack_config_uECC.h sets them
ifneq ($(NBT_BT_SRC_ECC),)
NBT_DEFS += -DuECC_ASM=uECC_asm_fast
endif
ifeq ($(NBT_ATT_SERVER),1)
NBT_DEFS += -DNBT_ATT_SERVER
NBT_BT_SRC_BLE += att_db.c att_server.c
endif
ifeq ($(NBT_NO_AVRCP),1)
NBT_DEFS += -DNSPIRE_BT_NO_AVRCP
NBT_BT_SRC_CLASSIC := $(filter-out avrcp.c avrcp_controller.c avrcp_target.c,$(NBT_BT_SRC_CLASSIC))
endif

NBT_SRC := $(NBT_ROOT)/port/nbt_hci_stack.c $(addprefix $(NBT_ROOT)/profiles/,$(NBT_PROFILES)) \
    $(addprefix $(BTSTACK)/src/,$(NBT_BT_SRC_CORE)) \
    $(addprefix $(BTSTACK)/src/classic/,$(NBT_BT_SRC_CLASSIC)) \
    $(addprefix $(BTSTACK)/src/ble/,$(NBT_BT_SRC_BLE)) \
    $(addprefix $(BTSTACK)/src/ble/gatt-service/,$(NBT_BT_SRC_GATT)) $(NBT_BT_SRC_ECC) \
    $(addprefix $(BTSTACK)/3rd-party/bluedroid/encoder/srce/,$(NBT_BT_SRC_SBC_ENC)) \
    $(addprefix $(BTSTACK)/3rd-party/bluedroid/decoder/srce/,$(NBT_BT_SRC_SBC_DEC))

NBT_INC := -I$(NBT_ROOT)/config -I$(NBT_ROOT)/include -I$(NBT_ROOT)/profiles -I$(USBPAD_DIR) \
    -I$(BTSTACK)/src -I$(BTSTACK)/src/ble -I$(BTSTACK)/src/classic \
    -I$(BTSTACK)/3rd-party/bluedroid/encoder/include -I$(BTSTACK)/3rd-party/bluedroid/decoder/include \
    -I$(BTSTACK)/3rd-party/yxml -I$(BTSTACK)/3rd-party/micro-ecc

NBT_CFLAGS := $(NBT_DEFS) $(NBT_INC)

# The SBC encoder's files: build them at -O2 (tests/profiles/sbc_cost: as
# fast as -O3 with 30% less code; -Os costs +23% cycles) with bluedroid's
# default options (SBC_IS_64_MULT_IN_WINDOW_ACCU is 54% slower on ARMv5).
NBT_SBC_ENC_SRC := $(addprefix $(BTSTACK)/3rd-party/bluedroid/encoder/srce/,$(NBT_BT_SRC_SBC_ENC))
# Every file a build should make -O2 (the rest -Os): the SBC encoder's,
# profiles/nbt_sbc.c (the A2DP source's frame encoder, Bluedroid's bit for
# bit, 1.2x+ faster: tests/profiles/sbc_cost) and profiles/nbt_audio.c (the
# resampler's and the ring's loops run every GBA frame: gpSP's
# tests/bt/btbench.py).
NBT_O2_SRC := $(NBT_SBC_ENC_SRC) $(NBT_ROOT)/profiles/nbt_sbc.c $(NBT_ROOT)/profiles/nbt_audio.c
