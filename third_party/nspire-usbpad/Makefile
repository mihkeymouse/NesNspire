# nspire-usbpad build.
#
# Everything is picked up by wildcard, so module authors never edit this file:
#   src/*.c        library (core, desc, class_*.c, backend_*.c, helpers)
#   tests/*_test.c one test program each, linked against the library
#   src/*.mk, tests/*.mk  optional fragments a module may add, see below
#
#   make            build/host/libusbpad.a (native) + build/nspire/libusbpad.a
#   make test       native tests (ASan+UBSan), the same tests under
#                   qemu-arm -cpu arm926 (ARMv5 build), then armcheck
#   make armcheck   calculator objects: no instruction newer than ARMv5; core,
#                   desc and classes call nothing outside an allowlist, and
#                   tests/check_no_svc.sh finds no svc and no outside call
#                   reachable from Backend A's USB callbacks or any class
#                   method (no Ndless syscalls in the OS USB task)
#   make clean
#
# Build flavours: host (native lib for other host-side tests), asan (native
# tests), qemu (arm-none-eabi-gcc + newlib, run under qemu-arm), nspire
# (nspire-gcc, the calculator library). host/asan/qemu define
# USBPAD_HOST_TEST; nspire-gcc defines _TINSPIRE. Every src/*.c must compile
# in all four (a backend may compile to a fake/stub when !_TINSPIRE).
#
# libusbpad.a holds ONE prelinked object (ld -r of all src objects): the
# class/backend registries use weak references, which would not pull members
# out of an ordinary multi-member archive.
#
# Fragment variables (append with +=):
#   HOST_EXTRA_SRCS     extra sources for host/asan/qemu libraries
#   NSPIRE_EXTRA_SRCS   extra sources for the calculator library
#                       (e.g. $(SHIM)/usbshim.c; compiled where it lives)
#   HOST_CFLAGS_EXTRA   extra flags for host/asan/qemu (e.g. -I$(SHIM))
#   NSPIRE_CFLAGS_EXTRA extra flags for nspire
#   <test>_SRCS         extra sources linked into tests/<test>.c
#   <test>_LDLIBS       extra native libraries for that test (e.g. -lpthread)
#   <test>_NOQEMU = 1   don't build/run that test under qemu-arm
# Object files are named after the source's basename: keep basenames unique.

SHIM     ?= ../nspire-usbshim
QEMU     ?= $(HOME)/nspire/build/tools/qemu/root/usr/bin/qemu-arm
HOSTCC   ?= gcc
ARMCC    ?= arm-none-eabi-gcc
NSPIRECC ?= nspire-gcc
ARMLD    ?= arm-none-eabi-ld
ARMAR    ?= arm-none-eabi-ar
OBJDUMP  ?= arm-none-eabi-objdump
NM       ?= arm-none-eabi-nm

B := build

HOST_EXTRA_SRCS     :=
NSPIRE_EXTRA_SRCS   :=
HOST_CFLAGS_EXTRA   :=
NSPIRE_CFLAGS_EXTRA :=
-include $(sort $(wildcard src/*.mk tests/*.mk))

SRCS   := $(sort $(wildcard src/*.c))
TESTS  := $(sort $(patsubst tests/%.c,%,$(wildcard tests/*_test.c)))
NCLASS := $(words $(wildcard src/class_*.c))
HDRS   := $(wildcard *.h src/*.h tests/*.h tests/corpus/*.h $(SHIM)/*.h)

WARN      := -std=c99 -Wall -Wextra -Werror
INC       := -I. -Isrc
ARCH      := -march=armv5te -mtune=arm926ej-s -marm
CF_host   := $(WARN) -O2 -g $(INC) -DUSBPAD_HOST_TEST $(HOST_CFLAGS_EXTRA)
CF_asan   := $(CF_host) -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer
CF_qemu   := $(WARN) -O2 $(ARCH) $(INC) -DUSBPAD_HOST_TEST $(HOST_CFLAGS_EXTRA)
CF_nspire := $(WARN) -O2 -marm -ffunction-sections -fdata-sections $(INC) $(NSPIRE_CFLAGS_EXTRA)
CC_host   := $(HOSTCC)
CC_asan   := $(HOSTCC)
CC_qemu   := $(ARMCC)
CC_nspire := $(NSPIRECC)
LD_host   := $(HOSTCC) -r -nostdlib -o
LD_asan   := $(HOSTCC) -r -nostdlib -o
LD_qemu   := $(ARMLD) -r -o
LD_nspire := $(ARMLD) -r -o
AR_host   := ar
AR_asan   := ar
AR_qemu   := $(ARMAR)
AR_nspire := $(ARMAR)
SRCS_host   := $(SRCS) $(HOST_EXTRA_SRCS)
SRCS_asan   := $(SRCS) $(HOST_EXTRA_SRCS)
SRCS_qemu   := $(SRCS) $(HOST_EXTRA_SRCS)
SRCS_nspire := $(SRCS) $(NSPIRE_EXTRA_SRCS)

objs = $(foreach s,$(SRCS_$(1)),$(B)/$(1)/obj/$(notdir $(s:.c=.o)))

.PHONY: all test armcheck clean
all: $(B)/host/libusbpad.a $(B)/nspire/libusbpad.a

# $(1) flavour, $(2) source
define OBJ_RULE
$(B)/$(1)/obj/$(notdir $(2:.c=.o)): $(2) $(HDRS) Makefile | $(B)/$(1)/obj
	$$(CC_$(1)) $$(CF_$(1)) -c $$< -o $$@
endef

define LIB_RULE
$(B)/$(1)/obj:
	mkdir -p $$@
$(foreach s,$(SRCS_$(1)),$(eval $(call OBJ_RULE,$(1),$(s))))
$(B)/$(1)/usbpad_all.o: $(call objs,$(1))
	$$(LD_$(1)) $$@ $$^
$(B)/$(1)/libusbpad.a: $(B)/$(1)/usbpad_all.o
	rm -f $$@
	$$(AR_$(1)) rcs $$@ $$<
endef
$(foreach f,host asan qemu nspire,$(eval $(call LIB_RULE,$(f))))

TEST_DEFS := -DUSBPAD_TEST_NCLASS=$(NCLASS) -Itests

# tests/newlib_shim.c is a verbatim copy (see its header) and needs
# -fno-builtin-malloc: otherwise gcc 14 -O2 turns calloc's malloc + memset
# back into a call to calloc, i.e. calloc calls itself forever.
$(B)/qemu/newlib_shim.o: tests/newlib_shim.c Makefile | $(B)/qemu/obj
	$(ARMCC) $(CF_qemu) -fno-builtin-malloc -c $< -o $@

define TEST_RULE
$(B)/asan/$(1): tests/$(1).c $$($(1)_SRCS) $(B)/asan/libusbpad.a $(HDRS)
	$(HOSTCC) $$(CF_asan) $(TEST_DEFS) tests/$(1).c $$($(1)_SRCS) $(B)/asan/libusbpad.a $$($(1)_LDLIBS) -o $$@
$(B)/qemu/$(1): tests/$(1).c $$($(1)_SRCS) $(B)/qemu/newlib_shim.o $(B)/qemu/libusbpad.a $(HDRS)
	$(ARMCC) $$(CF_qemu) $(TEST_DEFS) -specs=rdimon.specs tests/$(1).c $$($(1)_SRCS) $(B)/qemu/newlib_shim.o $(B)/qemu/libusbpad.a -o $$@
endef
$(foreach t,$(TESTS),$(eval $(call TEST_RULE,$(t))))

QEMU_TESTS := $(foreach t,$(TESTS),$(if $($(t)_NOQEMU),,$(t)))

test: $(foreach t,$(TESTS),$(B)/asan/$(t)) $(foreach t,$(QEMU_TESTS),$(B)/qemu/$(t)) $(B)/host/libusbpad.a armcheck
	@set -e; for t in $(TESTS); do echo "== native $$t"; $(B)/asan/$$t; done
	@set -e; for t in $(QEMU_TESTS); do echo "== qemu-arm $$t"; $(QEMU) -cpu arm926 $(B)/qemu/$$t; done
	@echo "== all tests passed ($(words $(TESTS)) native, $(words $(QEMU_TESTS)) qemu-arm)"

# Instructions newer than ARMv5TE (same list as nspire-usbshim/tests/run.sh,
# 2cea880). Spelled out: smla[dl] would also match ARMv4 smlal.
V6_INSNS := (uxt|sxt|rev|ldrex|strex|pkh|usat|ssat|smlad|smlald|smlsd|smlsld|smuad|smusd|movw|movt|vld|vst|vmov)[a-z0-9.]*
# What core, desc and class objects may call: no Ndless syscall (malloc,
# printf, ...) may be reachable from the OS USB task.
ALLOWED_UNDEF := ^(usbpad_|memcpy$$|memset$$|memmove$$|memcmp$$|__aeabi_|__gnu_)
PURE_OBJS = $(foreach s,$(filter-out src/backend_%,$(SRCS)),$(B)/nspire/obj/$(notdir $(s:.c=.o)))

armcheck: $(B)/nspire/libusbpad.a tests/check_no_svc.sh
	@if $(OBJDUMP) -d $(call objs,nspire) | grep -E -w '$(V6_INSNS)'; then \
		echo "armcheck: instructions newer than ARMv5"; exit 1; fi
	@bad=0; for o in $(PURE_OBJS); do \
		u=$$($(NM) -u $$o | awk '{print $$2}' | grep -E -v '$(ALLOWED_UNDEF)' || true); \
		if [ -n "$$u" ]; then echo "armcheck: $$o calls outside the allowlist: $$u"; bad=1; fi; \
		if $(OBJDUMP) -d $$o | grep -q -w 'svc'; then echo "armcheck: $$o contains svc"; bad=1; fi; \
	done; exit $$bad
	@tests/check_no_svc.sh $(call objs,nspire)
	@missing=$$($(NM) $(B)/nspire/usbpad_all.o | awk '$$1=="w" && $$2 ~ /^usbpad_(class|backend)_/ {print $$2}' | tr '\n' ' '); \
		[ -z "$$missing" ] || echo "armcheck: not built yet (weak, NULL at run time): $$missing"
	@echo "armcheck: ARMv5 only, $$(stat -c %s $(B)/nspire/usbpad_all.o) bytes prelinked"

clean:
	rm -rf $(B)
