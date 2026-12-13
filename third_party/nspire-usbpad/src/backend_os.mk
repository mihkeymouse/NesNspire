# Backend A (src/backend_os.c): nspire-usbshim, compiled where it lives
# (SHIM ?= ../nspire-usbshim, commit d99f163 or later: resident callbacks
# and the captured TI status ABI; compiled in place).
# Host flavours get only its header: tests/os_fake supplies the shim natively
# and #includes the real usbshim.c under qemu-arm.
NSPIRE_EXTRA_SRCS   += $(SHIM)/usbshim.c
NSPIRE_CFLAGS_EXTRA += -I$(SHIM)
HOST_CFLAGS_EXTRA   += -I$(SHIM)
