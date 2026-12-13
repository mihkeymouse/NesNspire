TARGET := NesNspire
# The program file: _NesNspire.tns, so it is the first file of its folder in the OS's list (as gpSP's _gpSP.tns)
PROGRAM := _$(TARGET).tns
GCC := nspire-gcc
CXX := nspire-g++
GENZEHN := genzehn
MAKE_PRG := make-prg

OBJS := \
	src/ndless/InfoNES_System_Ndless.o \
	src/ndless/nes_platform.o \
	src/ndless/pacer.o \
	src/ndless/ptimer.o \
	src/ndless/tickrate.o \
	src/ndless/rom_source.o \
	src/ndless/menu/nes_menu.o \
	src/ndless/menu/nes_menu_screens.o \
	src/ndless/menu/nspire_ui.o \
	src/ndless/menu/nes_settings.o \
	src/ndless/menu/nes_osd.o \
	src/ndless/nes_sound.o \
	src/InfoNES.o \
	src/InfoNES_Mapper.o \
	src/InfoNES_pAPU.o \
	src/K6502.o \
	src/K6502_arm.o \
	src/NES_Video.o \
	src/NES_State.o

# -MMD: an object is made again when a header it includes changes
# K6502_ASM: the CPU core's K6502_Step() is src/K6502_arm.S ( without it, and without K6502_arm.o above,
# the C++ one in src/K6502.cpp )
CFLAGS := -O3 -marm -Isrc -Wall -MMD -MP -DK6502_ASM
CXXFLAGS := $(CFLAGS) -fno-exceptions -fno-rtti
LDFLAGS := -Wl,--gc-sections

# ---- USB sound (and the USB port's care that comes with it): gpSP's device layer, vendored.
# src/ndless/dev/README.md says which file is whose; third_party/README.md names the libraries' commits.
# Rules that are not to be changed without reading those:
#  - the device files are C (gnu99, -funsigned-char), never C++;
#  - the sound driver's -DUA_NX=4 -DUA_NF=14 -DUA_START_ONE -DRING_FRAMES=16384 go to every object that includes
#    pcm.h (all of DEV_OBJS get them);
#  - exactly one nspire-usbshim/usbshim.c in the link: the one inside the pad library's usbpad_all.o;
#  - usbpad_all.o is linked as a copy whose nspire_usbpad_active is renamed usbpad_lib_active (the glue has the
#    name and calls the library's by the new one);
#  - the libraries are built here, in third_party/*/build, never in their own repositories.
DEV := src/ndless/dev
TP := third_party
OBJCOPY := arm-none-eabi-objcopy
AR := arm-none-eabi-ar
DEV_O3 := nspire_audio
DEV_O2 := nspire_os nspire_usbport nspire_arbiter nspire_padstatus nspire_usbpad_glue dev_pace dev_host \
          dev_link_stub devices_nspire
DEV_OS := nspire_exit nspire_padlog nspire_usbcycle nspire_usbquiet nspire_bt_glue nspire_bt_page dev_bt dev_log \
          dev_exit_wraps
DEV_OBJS := $(addprefix $(DEV)/,$(addsuffix .o,$(DEV_O3) $(DEV_O2) $(DEV_OS))) \
            $(DEV)/audio_pcm.o $(DEV)/audio_uac.o $(DEV)/audio_os.o
USBPAD_LIB := $(TP)/nspire-usbpad/build/nspire/libusbpad.a
USBPAD_OBJ := $(TP)/nspire-usbpad/build/nspire/usbpad_nes.o
# Bluetooth: the owner's nspire-bt (BTstack, the calculator's port and USB transport, the profiles) with LE
# controllers and without AVRCP (gpSP's BT_LE=full BT_AVRCP=0): its own Makefile's NBT_NO_AVRCP=1.
BT_LIB := $(TP)/nspire-bt/build/nspire/libnspirebt-noavrcp.a
BUILD_ID := build/nes_build_id.h
DEV_DEFS := -DNSPIRE_RUNTIME_AUDIO \
            -DRING_FRAMES=16384 -DUA_NX=4 -DUA_NF=14 -DUA_START_ONE
DEV_FLAGS := -marm -march=armv5te -mtune=arm926ej-s -std=gnu99 -msoft-float -funsigned-char -fno-common \
             -fomit-frame-pointer -ffast-math -ffunction-sections -D_GNU_SOURCE -Wall -Wno-format-truncation -MMD -MP \
             -Isrc/ndless -I$(DEV) -I$(DEV)/compat -Ibuild \
             -I$(TP)/nspire-usbpad -I$(TP)/nspire-usbshim -I$(TP)/nspire-usbaudio/src \
             -I$(TP)/nspire-bt/include -I$(TP)/nspire-bt/port $(DEV_DEFS)
$(addprefix $(DEV)/,$(addsuffix .o,$(DEV_O3))) $(DEV)/audio_pcm.o: DEV_OPT := -O3
$(addprefix $(DEV)/,$(addsuffix .o,$(DEV_O2))) $(DEV)/audio_os.o: DEV_OPT := -O2
$(addprefix $(DEV)/,$(addsuffix .o,$(DEV_OS))) $(DEV)/audio_uac.o: DEV_OPT := -Os -fdata-sections
OBJS += $(DEV_OBJS)
# ---- USB flash drive: the owner's nspire-usbms (its FatFs with it) under gpSP's nspire_drive.c, built as gpSP
# builds them (its Makefile's DRIVE_OBJS and DRIVE_FLAGS, nspire_cold.mk): all of it for size (gpSP, 2026-11-17:
# msc.c and usbms.c were 11.5 KB more at -O3, their retry loops inlined into every command, and each command
# waits on the drive for milliseconds); usbms_nspire.c through gpSP's wrapper nspire_drive_os.c, whose attach
# never returns an error to the OS after its match said yes (TI's OS then offers nothing more on that port).
# dev_drive.c is what NesNspire's frontend asks of the drive. Games are read; the library's writing calls are
# never called, and the linker leaves out what only they use.
USBMS := $(TP)/nspire-usbms
DRIVE_OBJS := $(addprefix $(DEV)/,nspire_drive.o dev_drive.o drive_msc.o drive_usbms.o drive_os.o drive_fs.o \
                drive_unicode.o)
$(DRIVE_OBJS): DEV_OPT := -Os -fdata-sections
$(DEV)/drive_fs.o $(DEV)/drive_unicode.o: DEV_OPT := -Os
$(DRIVE_OBJS): DEV_FLAGS += -I$(USBMS)
OBJS += $(DRIVE_OBJS)
# The drive's folders as the list's rows, its paths, and where a drive game's saves lie (the list's code: for size)
OBJS += src/ndless/drive_list.o
src/ndless/drive_list.o: CFLAGS := $(CFLAGS:-O3=-Os)
# abort() and the exit's watchdog backstop: src/ndless/dev/dev_exit_wraps.c
LDFLAGS += -Wl,--wrap=nspire_os_backstop_arm,--wrap=abort
# No format in the program prints a floating point number (tools/check_formats.sh looks, at every build): the
# printf family is newlib's integer-only one, without its 30 KB of floating point conversion.
# Only the four functions the program calls are renamed (a --defsym of one nobody calls would be a symbol at
# address 0): if another of the family comes into use, the link rule below stops and says so.
LDFLAGS += -Wl,--defsym=snprintf=sniprintf,--defsym=vsnprintf=vsniprintf,--defsym=fprintf=fiprintf,--defsym=vfprintf=vfiprintf

# What runs once a frame or less ( the menu, its drawing, the settings, save states, the screen and timer set-up,
# the frontend but for its scanline function, which says O3 for itself ) is compiled for size.
COLD_OBJS := src/ndless/menu/nes_menu.o src/ndless/menu/nes_menu_screens.o src/ndless/menu/nspire_ui.o \
             src/ndless/menu/nes_settings.o src/ndless/menu/nes_osd.o src/ndless/InfoNES_System_Ndless.o \
             src/ndless/nes_platform.o src/ndless/tickrate.o src/ndless/rom_source.o src/NES_State.o
$(COLD_OBJS): CFLAGS := $(CFLAGS:-O3=-Os)
$(COLD_OBJS): CXXFLAGS := $(CXXFLAGS:-O3=-Os)

# ---- Games in zip files: src/ndless/rom_zip.c (for size, like the rest of what runs once a game) and zlib's
# inflate, built here from the SDK's own zlib sources.
# The SDK's libz.a, which its linker adds by itself, is whole files compiled -O3: inflate with its gzip half and
# every function nothing calls, and crc32's 8 KB of tables, 33 KB in all, 21 KB of the compressed _NesNspire.tns.
# Here: for size, function by function (--gc-sections drops what nothing calls), NO_GZIP (a zip's deflate has no
# gzip header), and the CRC's one table made when it is first asked for (DYNAMIC_CRC_TABLE, NOBYFOUR: 1 KB of
# bss): 11 KB, 6 KB of _NesNspire.tns. An SDK without the sources links its libz.a.
ZLIB_DIR := $(shell dirname "$$(command -v $(GCC))")/../thirdparty/zlib
ZLIB_OBJS := $(if $(wildcard $(ZLIB_DIR)/inflate.c),$(addprefix build/zlib/,inflate.o inffast.o inftrees.o zutil.o adler32.o crc32.o))
ZLIB_FLAGS := -Os -marm -DNO_GZIP -DDYNAMIC_CRC_TABLE -DNOBYFOUR -DHAVE_HIDDEN -ffunction-sections -fdata-sections
OBJS += src/ndless/rom_zip.o $(ZLIB_OBJS)
ifeq ($(ZLIB_OBJS),)
$(info zlib: no sources in the SDK ($(ZLIB_DIR)): its libz.a is linked, and _NesNspire.tns is 15 KB bigger for it)
endif
src/ndless/rom_zip.o: CFLAGS := $(CFLAGS:-O3=-Os)
build/zlib/%.o: $(ZLIB_DIR)/%.c
	@mkdir -p build/zlib
	$(GCC) $(ZLIB_FLAGS) -c $< -o $@

.PHONY: all clean FORCE
all: $(PROGRAM)

# The program file is compressed (zlib; Ndless's own loader unpacks it, as it does the owner's gpSP and
# PocketSNES): a little over half the size. The settings NesNspire keeps behind the program in its file
# (src/ndless/menu/nes_selfstore.h) lie after what the loader reads.
$(PROGRAM): $(TARGET).elf
	$(GENZEHN) --input $^ --output $(TARGET).zehn --name $(TARGET) --compress
	$(MAKE_PRG) $(TARGET).zehn $@

$(TARGET).elf: $(OBJS) $(USBPAD_OBJ) $(BT_LIB)
	tools/check_formats.sh
	$(CXX) $^ -o $@ $(LDFLAGS)
	@if arm-none-eabi-nm $@ | grep -qE ' (_svfprintf_r|_vfprintf_r)$$'; then \
	  echo "$@: newlib's floating point printf is linked: a printf function without its --defsym (Makefile, LDFLAGS)"; rm -f $@; exit 1; fi

# The mapper file's variables stay in the order written: a save state keeps what lies between its two marks
# (src/NES_State.cpp), and the check fails the build if a variable is outside them.
# It is compiled for size (InfoNES_Mapper.h, MAP_FAST: the few functions that are not).
src/InfoNES_Mapper.o: src/InfoNES_Mapper.cpp
	$(CXX) $(CXXFLAGS:-O3=-Os) -fno-toplevel-reorder -c $< -o $@
	tools/check_mapper_state.sh arm-none-eabi-nm $@

$(DEV)/%.o: $(DEV)/%.c | $(BUILD_ID)
	$(GCC) $(DEV_FLAGS) $(DEV_OPT) -c $< -o $@
$(DEV)/audio_pcm.o: $(TP)/nspire-usbaudio/src/pcm.c
	$(GCC) $(DEV_FLAGS) $(DEV_OPT) -c $< -o $@
$(DEV)/audio_uac.o: $(TP)/nspire-usbaudio/src/uac.c
	$(GCC) $(DEV_FLAGS) $(DEV_OPT) -c $< -o $@
# ua_os.c through gpSP's wrapper: it leaves the PlayStation pads' audio interfaces to the pad driver
$(DEV)/audio_os.o: $(DEV)/nspire_audio_os.c $(TP)/nspire-usbaudio/src/ua_os.c
	$(GCC) $(DEV_FLAGS) $(DEV_OPT) -c $< -o $@

$(DEV)/drive_msc.o: $(USBMS)/msc.c
	$(GCC) $(DEV_FLAGS) $(DEV_OPT) -c $< -o $@
$(DEV)/drive_usbms.o: $(USBMS)/usbms.c
	$(GCC) $(DEV_FLAGS) $(DEV_OPT) -c $< -o $@
$(DEV)/drive_fs.o: $(USBMS)/fatfs/ff.c
	$(GCC) $(DEV_FLAGS) $(DEV_OPT) -c $< -o $@
$(DEV)/drive_unicode.o: $(USBMS)/fatfs/ffunicode.c
	$(GCC) $(DEV_FLAGS) $(DEV_OPT) -c $< -o $@
$(DEV)/drive_os.o: $(DEV)/nspire_drive_os.c $(USBMS)/usbms_nspire.c
	$(GCC) $(DEV_FLAGS) $(DEV_OPT) -c $< -o $@

# The pad library by its own Makefile (it says when it is out of date), with this tree's shim.
$(USBPAD_LIB): FORCE
	$(MAKE) -C $(TP)/nspire-usbpad build/nspire/libusbpad.a SHIM=../nspire-usbshim
$(BT_LIB): FORCE
	$(MAKE) -C $(TP)/nspire-bt lib NBT_NO_AVRCP=1 BTSTACK=../btstack USBSHIM=../nspire-usbshim USBPAD_DIR=../nspire-usbpad
$(USBPAD_OBJ): $(USBPAD_LIB)
	$(AR) p $< usbpad_all.o > $@
	$(OBJCOPY) --redefine-sym nspire_usbpad_active=usbpad_lib_active $@

# The commit and the time of the build, for the layer's logs (written again only when the commit changes)
$(BUILD_ID): FORCE
	@mkdir -p build
	@sh $(DEV)/build_id.sh $@
$(DEV)/nspire_padlog.o $(DEV)/dev_log.o $(DEV)/dev_host.o $(DEV)/nspire_bt_glue.o: $(BUILD_ID)
FORCE:

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

%.o: %.c
	$(GCC) $(CFLAGS) -c $< -o $@

%.o: %.S
	$(GCC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(OBJS:.o=.d) $(TARGET).elf $(TARGET).zehn $(PROGRAM) $(TARGET).tns $(USBPAD_OBJ) $(BUILD_ID)

-include $(OBJS:.o=.d)
