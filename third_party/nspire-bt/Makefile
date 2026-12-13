# nspire-bt: one Makefile for everything (the profiles' file list is
# profiles.mk, shared with pc/Makefile and tests/profiles/Makefile).
#
#   make                lib + bt_demo.tns
#   make lib            build/nspire/libnspirebt.a: what gpSP links. The
#                       profiles (nspire_bt.h), BTstack (core, Classic, LE,
#                       SBC), the calculator port (bt_port.h) and its USB
#                       transport, BTstack's embedded run loop and Realtek
#                       chipset: -Os, function/data sections, the SBC
#                       encoder at -O2 (docs/profiles.md "SBC cost"). No
#                       nspire-usbshim: gpSP links one copy of it for all its
#                       USB drivers (USBSHIM= for its headers only).
#   make host           build/host/libnspirebt.a: the same profiles and
#                       BTstack for the PC (gcc), on the host port
#                       (bt_port_host.h: a transport the program brings), for
#                       gpSP's PC tests and anything that wants the real
#                       profile code on a PC.
#   make demo           bt_demo.tns (the port's hardware test) and
#                       build/nspire/libbtport.a (port + transport + usbshim)
#   make pc             the PC harness (pc/build/nspire_bt_harness, libusb)
#   make test           tests/transport/run.sh and tests/profiles/run.sh
#                       (host tests, ARMv5 under qemu, the calculator builds,
#                       armcheck, check_no_svc), and the PC harness builds
#   make sizes          code/RAM of bt_demo.tns, libbtport.a, libnspirebt.a
#   make clean
# Needs the Ndless toolchain (. ~/nspire/build/env.sh) for the calculator
# parts; gcc, qemu-arm, zstd for the tests.
#
# One BTstack configuration: config/btstack_config.h (the calculator, the
# demo, the tests, the PC). -DNSPIRE_BT_LOG_INFO adds BTstack's log_info
# lines (the demo and the tests; not gpSP: their strings cost ~20 KB).

NBT_ROOT   := .
BTSTACK    ?= ../btstack
USBSHIM    ?= ../../usb8/nspire-usbshim
USBPAD_DIR ?= ../../usb8/nspire-usbpad-pad
include profiles.mk

QEMU       ?= $(HOME)/nspire/build/tools/qemu/root/usr/bin/qemu-arm
HOSTCC     ?= gcc
ARMCC      ?= arm-none-eabi-gcc
NSPIRECC   ?= nspire-gcc
AR         ?= arm-none-eabi-ar
GENZEHN    ?= genzehn
OBJDUMP    ?= arm-none-eabi-objdump
SIZE       ?= arm-none-eabi-size
B := build

# BTstack: what the port needs beyond the profiles' set
BT_PORTSIDE := $(BTSTACK)/platform/embedded/btstack_run_loop_embedded.c
BT_REALTEK  := $(BTSTACK)/chipset/realtek/btstack_chipset_realtek.c
# the demo's BTstack (it needs no profiles)
BT_DEMO_CORE := $(addprefix $(BTSTACK)/src/,hci.c hci_cmd.c hci_dump.c l2cap.c l2cap_signaling.c \
	btstack_run_loop.c btstack_memory.c btstack_memory_pool.c btstack_linked_list.c btstack_util.c \
	btstack_tlv.c ad_parser.c classic/btstack_link_key_db_tlv.c)
PORT_SHARED := port/bt_port_log.c port/bt_port_tlv.c port/bt_port_fw.c port/bt_port_chip.c
PORT := port/bt_port.c $(PORT_SHARED) transport/hci_transport_nspire_usb.c transport/nspire_usb_hci.c
HDRS := $(wildcard include/*.h port/*.h transport/*.h profiles/*.h tests/transport/*.h config/*.h $(USBSHIM)/*.h)

INC = -Iconfig -Iport -Iinclude -Itransport -I$(USBSHIM) -I$(BTSTACK)/src -I$(BTSTACK)/src/classic \
	-I$(BTSTACK)/platform/embedded -I$(BTSTACK)/chipset/realtek
WARN := -Wall -Wextra -Werror
# BTstack's own files: its warnings are not ours to fix
BTWARN := -w

# ---- calculator ------------------------------------------------------------
NFLAGS := -std=gnu99 -Os -marm -ffunction-sections -fdata-sections
N := $(B)/nspire
nobj = $(N)/$(subst /,_,$(basename $(1))).o
PORT_N    := $(foreach s,$(PORT),$(call nobj,$(s)))
DEMO_CORE_N := $(foreach s,$(BT_DEMO_CORE),$(N)/demo_bt_$(basename $(notdir $(s))).o)
SIDE_N    := $(N)/btstack_run_loop_embedded.o $(N)/btstack_chipset_realtek.o
DEMO_N    := $(N)/demo_bt_demo.o $(N)/demo_os_sleep.o

all: lib bt_demo.tns
# The library's options (profiles.mk): NBT_NO_LE=1, NBT_LE_SCAN_ONLY=1,
# NBT_NO_AVRCP=1; each set builds apart (build/nspire/lib<variant>/) into
# build/nspire/libnspirebt<variant>.a (make -s lib-path says which).
NBT_VARIANT := $(if $(filter 1,$(NBT_NO_LE)),-nole,$(if $(filter 1,$(NBT_LE_SCAN_ONLY)),-lescan))$(if $(filter 1,$(NBT_NO_AVRCP)),-noavrcp)
LIBA := $(N)/libnspirebt$(NBT_VARIANT).a
L := $(N)/lib$(NBT_VARIANT)
lib: $(LIBA)
lib-path:
	@echo $(LIBA)
demo: bt_demo.tns $(N)/libbtport.a

$(N) $(L) $(L)/sbc:
	mkdir -p $@

# the port and the demo: our code, every warning an error
define N_PORT
$(call nobj,$(1)): $(1) $(HDRS) Makefile | $(N)
	$$(NSPIRECC) $$(NFLAGS) $$(WARN) $$(INC) -c $$< -o $$@
endef
$(foreach s,$(PORT) demo/bt_demo.c demo/os_sleep.c,$(eval $(call N_PORT,$(s))))
$(foreach s,demo/bt_demo.c,$(call nobj,$(s))): NFLAGS += -DNSPIRE_BT_LOG_INFO
define N_DEMO_CORE
$(N)/demo_bt_$(basename $(notdir $(1))).o: $(1) $(HDRS) Makefile | $(N)
	$$(NSPIRECC) $$(NFLAGS) -DNSPIRE_BT_LOG_INFO $$(BTWARN) $$(INC) -c $$< -o $$@
endef
$(foreach s,$(BT_DEMO_CORE),$(eval $(call N_DEMO_CORE,$(s))))
$(N)/btstack_run_loop_embedded.o: $(BT_PORTSIDE) $(HDRS) Makefile | $(N)
	$(NSPIRECC) $(NFLAGS) $(BTWARN) $(INC) -c $< -o $@
$(N)/btstack_chipset_realtek.o: $(BT_REALTEK) port/bt_port_realtek_glue.h $(HDRS) Makefile | $(N)
	$(NSPIRECC) $(NFLAGS) $(BTWARN) $(INC) -include port/bt_port_realtek_glue.h -c $< -o $@
$(N)/usbshim.o: $(USBSHIM)/usbshim.c $(USBSHIM)/usbshim.h | $(N)
	$(NSPIRECC) $(NFLAGS) $(WARN) -c $< -o $@

# bt_demo's port library (with usbshim: the demo is alone on the OS's USB)
$(N)/libbtport.a: $(PORT_N) $(SIDE_N) $(N)/usbshim.o
	rm -f $@
	$(AR) rcs $@ $^
$(N)/bt_demo.elf: $(DEMO_N) $(N)/libbtport.a $(DEMO_CORE_N)
	$(NSPIRECC) -Wl,--gc-sections $(DEMO_N) $(DEMO_CORE_N) $(N)/libbtport.a -lnspireio -o $@
bt_demo.tns: $(N)/bt_demo.elf
	$(GENZEHN) --input $< --output $@ --name "bt_demo" --version 1 --author "nspire-bt" \
	  --color-support=true --clickpad-support=false --240x320-support=true --compress \
	  --ndless-min 31 --ndless-rev-min 2001 --uses-lcd-blit false

# gpSP's library: the profiles and BTstack (profiles.mk), the port.
# gpSP's flags where they matter to the ABI (soft float, unsigned char,
# no common), ARMv5TE for the ARM926EJ-S.
LIBFLAGS := -std=gnu99 -Os -marm -march=armv5te -mtune=arm926ej-s -msoft-float -funsigned-char -fno-common \
	-ffunction-sections -fdata-sections
LIB_INC := $(NBT_CFLAGS) -Iport -Itransport -I$(USBSHIM) -I$(BTSTACK)/platform/embedded -I$(BTSTACK)/chipset/realtek
lobj = $(L)/$(basename $(notdir $(1))).o
LIB_BT_SRC := $(filter-out $(NBT_SBC_ENC_SRC) $(addprefix $(NBT_ROOT)/profiles/,$(NBT_PROFILES)),$(NBT_SRC)) $(BT_PORTSIDE)
LIB_OURS := $(addprefix profiles/,$(NBT_PROFILES)) $(PORT)
LIB_OBJ := $(foreach s,$(LIB_OURS) $(LIB_BT_SRC),$(call lobj,$(s))) $(L)/btstack_chipset_realtek.o \
	$(foreach s,$(NBT_SBC_ENC_SRC),$(L)/sbc/$(basename $(notdir $(s))).o)
define L_OURS
$(call lobj,$(1)): $(1) $(HDRS) Makefile | $(L)
	$$(NSPIRECC) $$(LIBFLAGS) $$(WARN) -Wno-unused-parameter $$(LIB_INC) -c $$< -o $$@
endef
$(foreach s,$(LIB_OURS),$(eval $(call L_OURS,$(s))))
$(call lobj,profiles/nbt_sbc.c) $(call lobj,profiles/nbt_audio.c): LIBFLAGS := $(LIBFLAGS:-Os=-O2)   # (profiles.mk NBT_O2_SRC)
define L_BT
$(call lobj,$(1)): $(1) $(HDRS) Makefile | $(L)
	$$(NSPIRECC) $$(LIBFLAGS) $$(BTWARN) $$(LIB_INC) -c $$< -o $$@
endef
$(foreach s,$(LIB_BT_SRC),$(eval $(call L_BT,$(s))))
$(L)/nbt_hci_stack.o: $(BTSTACK)/src/hci.c
define L_SBC
$(L)/sbc/$(basename $(notdir $(1))).o: $(1) $(HDRS) Makefile | $(L)/sbc
	$$(NSPIRECC) $$(LIBFLAGS:-Os=-O2) $$(BTWARN) $$(LIB_INC) -c $$< -o $$@
endef
$(foreach s,$(NBT_SBC_ENC_SRC),$(eval $(call L_SBC,$(s))))
$(L)/btstack_chipset_realtek.o: $(BT_REALTEK) port/bt_port_realtek_glue.h $(HDRS) Makefile | $(L)
	$(NSPIRECC) $(LIBFLAGS) $(BTWARN) $(LIB_INC) -include port/bt_port_realtek_glue.h -c $< -o $@
$(LIBA): $(LIB_OBJ)
	rm -f $@
	$(AR) rcs $@ $^

# ---- the PC: the host library -------------------------------------------------
H := $(B)/host
HLFLAGS := -std=gnu99 -O1 -g -ffunction-sections -fdata-sections
HL_INC := $(NBT_CFLAGS) -Iport -I$(BTSTACK)/platform/embedded -I$(BTSTACK)/chipset/realtek
hlobj = $(H)/lib/$(basename $(notdir $(1))).o
HL_OURS := $(addprefix profiles/,$(NBT_PROFILES)) port/bt_port_host.c $(PORT_SHARED)
HL_BT := $(filter-out $(addprefix $(NBT_ROOT)/profiles/,$(NBT_PROFILES)),$(NBT_SRC)) $(BT_PORTSIDE)
HL_OBJ := $(foreach s,$(HL_OURS) $(HL_BT),$(call hlobj,$(s))) $(H)/lib/btstack_chipset_realtek.o
$(H)/lib:
	mkdir -p $@
define HL_RULE_OURS
$(call hlobj,$(1)): $(1) $(HDRS) Makefile | $(H)/lib
	$$(HOSTCC) $$(HLFLAGS) $$(WARN) -Wno-unused-parameter $$(HL_INC) -c $$< -o $$@
endef
$(foreach s,$(HL_OURS),$(eval $(call HL_RULE_OURS,$(s))))
define HL_RULE_BT
$(call hlobj,$(1)): $(1) $(HDRS) Makefile | $(H)/lib
	$$(HOSTCC) $$(HLFLAGS) $$(BTWARN) $$(HL_INC) -c $$< -o $$@
endef
$(foreach s,$(HL_BT),$(eval $(call HL_RULE_BT,$(s))))
$(H)/lib/nbt_hci_stack.o: $(BTSTACK)/src/hci.c
$(H)/lib/btstack_chipset_realtek.o: $(BT_REALTEK) port/bt_port_realtek_glue.h $(HDRS) Makefile | $(H)/lib
	$(HOSTCC) $(HLFLAGS) $(BTWARN) $(HL_INC) -include port/bt_port_realtek_glue.h -c $< -o $@
$(H)/libnspirebt.a: $(HL_OBJ)
	rm -f $@
	ar rcs $@ $^
host: $(H)/libnspirebt.a

# ---- the port's host tests (tests/transport) ----------------------------------
HFLAGS := -std=gnu99 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer \
	-DNUSB_OS_TEST -DNSPIRE_BT_LOG_INFO
hobj = $(H)/o/$(subst /,_,$(basename $(1))).o
TEST_SRC := tests/transport/fake_os.c tests/transport/fake_ctrl.c
$(H)/o:
	mkdir -p $@
define H_OWN
$(call hobj,$(1)): $(1) $(HDRS) Makefile | $(H)/o
	$$(HOSTCC) $$(HFLAGS) $$(WARN) $$(INC) -Itests/transport -c $$< -o $$@
endef
$(foreach s,$(PORT) $(TEST_SRC) tests/transport/usb_test.c tests/transport/stack_test.c,$(eval $(call H_OWN,$(s))))
define H_BT
$(H)/o/bt_$(basename $(notdir $(1))).o: $(1) $(HDRS) Makefile | $(H)/o
	$$(HOSTCC) $$(HFLAGS) $$(BTWARN) $$(INC) -c $$< -o $$@
endef
$(foreach s,$(BT_DEMO_CORE) $(BT_PORTSIDE),$(eval $(call H_BT,$(s))))
$(H)/o/bt_rtk.o: $(BT_REALTEK) port/bt_port_realtek_glue.h $(HDRS) Makefile | $(H)/o
	$(HOSTCC) $(HFLAGS) $(BTWARN) $(INC) -include port/bt_port_realtek_glue.h -c $< -o $@

$(H)/usb_test: $(call hobj,transport/nspire_usb_hci.c) $(foreach s,$(TEST_SRC) tests/transport/usb_test.c,$(call hobj,$(s)))
	$(HOSTCC) -fsanitize=address,undefined $^ -o $@
$(H)/stack_test: $(foreach s,$(PORT) $(TEST_SRC) tests/transport/stack_test.c,$(call hobj,$(s))) \
		$(foreach s,$(BT_DEMO_CORE) $(BT_PORTSIDE),$(H)/o/bt_$(basename $(notdir $(s))).o) $(H)/o/bt_rtk.o
	$(HOSTCC) -fsanitize=address,undefined $^ -o $@

# the USB layer's test as ARMv5 code (the calculator's instruction set and
# alignment rules), with newlib under qemu-arm
$(H)/usb_test_arm: transport/nspire_usb_hci.c $(TEST_SRC) tests/transport/usb_test.c $(USBSHIM)/tests/newlib_shim.c $(HDRS)
	$(ARMCC) -std=gnu99 -O2 -march=armv5te -mtune=arm926ej-s -marm -fno-builtin-malloc -DNUSB_OS_TEST $(WARN) \
	  -Wno-error=unused-parameter $(INC) -Itests/transport -specs=rdimon.specs \
	  transport/nspire_usb_hci.c $(TEST_SRC) tests/transport/usb_test.c $(USBSHIM)/tests/newlib_shim.c -o $@

# bt10 review: nbt_sbc_encode against Bluedroid's SBC_Encoder (test_sbc's
# 2288 runs, bit for bit) as the calculator runs them: ARMv5TE code at the
# library's flags (nbt_sbc.c and the encoder -O2), under qemu-arm's ARM926
SBC_ARM_SRC := $(NBT_SBC_ENC_SRC) $(wildcard $(BTSTACK)/3rd-party/bluedroid/decoder/srce/*.c) \
	$(BTSTACK)/src/classic/btstack_sbc_bluedroid.c $(BTSTACK)/src/classic/btstack_sbc_plc.c $(BTSTACK)/src/btstack_util.c
$(H)/test_sbc_arm: tests/profiles/test_sbc.c tests/profiles/stubs.c profiles/nbt_sbc.c profiles/nbt_sbc.h $(SBC_ARM_SRC) \
		$(USBSHIM)/tests/newlib_shim.c
	mkdir -p $(H)
	$(ARMCC) -std=gnu99 -O2 -march=armv5te -mtune=arm926ej-s -marm -msoft-float -funsigned-char -fno-builtin-malloc -w \
	  -DNSPIRE_BT_PC $(NBT_CFLAGS) -Itests/profiles -specs=rdimon.specs tests/profiles/test_sbc.c tests/profiles/stubs.c \
	  profiles/nbt_sbc.c $(SBC_ARM_SRC) $(USBSHIM)/tests/newlib_shim.c -lm -o $@

REAL_FW := $(wildcard /lib/firmware/rtl_bt/rtl8761bu_fw.bin.zst)
$(H)/fw/rtl8761bu_fw.bin: $(REAL_FW)
	mkdir -p $(H)/fw
	if [ -n "$(REAL_FW)" ]; then zstd -d -f -q $(REAL_FW) -o $@; else : > $@; fi

# (tests/transport/run.sh runs exactly this)
test-transport: $(H)/usb_test $(H)/stack_test $(H)/usb_test_arm $(H)/fw/rtl8761bu_fw.bin bt_demo.tns $(LIBA)
	$(H)/usb_test
	mkdir -p $(H)/stackdir
	$(H)/stack_test --dir=$(H)/stackdir $(if $(REAL_FW),--real=$(H)/fw/rtl8761bu_fw.bin)
	"$(QEMU)" -cpu arm926 $(H)/usb_test_arm
	$(MAKE) -s armcheck
	tests/transport/check_no_svc.sh $(PORT_N) $(N)/usbshim.o

test: test-transport host $(H)/test_sbc_arm
	tests/profiles/run.sh
	"$(QEMU)" -cpu arm926 $(H)/test_sbc_arm > $(H)/test_sbc_arm.txt; st=$$?; tail -2 $(H)/test_sbc_arm.txt; exit $$st
	$(MAKE) -s pc
	$(MAKE) -s lib NBT_NO_AVRCP=1
	$(MAKE) -s lib NBT_LE_SCAN_ONLY=1 NBT_NO_AVRCP=1
	$(MAKE) -s lib NBT_NO_LE=1
	@echo "the library's variants build (LE without AVRCP: gpSP's since r19-bt; LE scan only; Classic only)"

pc:
	$(MAKE) -C pc USBPAD_DIR=$(abspath $(USBPAD_DIR))

# no instruction newer than ARMv5 in what runs on the calculator
armcheck: $(N)/bt_demo.elf $(LIBA)
	@for f in $(N)/bt_demo.elf $(LIBA); do \
	  if $(OBJDUMP) -d $$f | grep -E -w \
	    '(uxt|sxt|rev|ldrex|strex|pkh|usat|ssat|smlad|smlald|smlsd|smlsld|smuad|smusd|movw|movt|vld|vst|vmov)[a-z0-9.]*'; then \
	    echo "$$f: instructions newer than ARMv5"; exit 1; fi; done
	@echo "armcheck: bt_demo.elf and libnspirebt.a are ARMv5 only"

sizes: bt_demo.tns $(N)/libbtport.a $(LIBA)
	@echo "bt_demo.tns: $$(stat -c %s bt_demo.tns) bytes (compressed Zehn)"
	@$(SIZE) $(N)/bt_demo.elf
	@echo "libbtport.a (port + transport + usbshim + run loop + Realtek chipset), per object:"
	@$(SIZE) -t $(N)/libbtport.a | tail -n +1
	@echo "libnspirebt.a (gpSP's: before --gc-sections), total:"
	@$(SIZE) -t $(LIBA) | tail -n 1

clean:
	rm -rf $(B) bt_demo.tns
	$(MAKE) -C pc clean
	$(MAKE) -C tests/profiles clean

.PHONY: all lib lib-path demo host test test-transport pc armcheck sizes clean
