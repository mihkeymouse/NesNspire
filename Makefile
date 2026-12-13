TARGET := NesNspire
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
	src/ndless/menu/nes_menu.o \
	src/ndless/menu/nes_menu_screens.o \
	src/ndless/menu/nspire_ui.o \
	src/ndless/menu/nes_settings.o \
	src/ndless/menu/nes_osd.o \
	src/InfoNES.o \
	src/InfoNES_Mapper.o \
	src/InfoNES_pAPU.o \
	src/K6502.o \
	src/NES_Video.o \
	src/NES_State.o

# -MMD: an object is made again when a header it includes changes
CFLAGS := -O3 -marm -Isrc -Wall -MMD -MP
CXXFLAGS := $(CFLAGS) -fno-exceptions -fno-rtti
LDFLAGS := -Wl,--gc-sections

all: $(TARGET).tns

$(TARGET).tns: $(TARGET).elf
	$(GENZEHN) --input $^ --output $(TARGET).zehn --name $(TARGET)
	$(MAKE_PRG) $(TARGET).zehn $@

$(TARGET).elf: $(OBJS)
	$(CXX) $^ -o $@ $(LDFLAGS)

# The mapper file's variables stay in the order written: a save state keeps what lies between its two marks
# (src/NES_State.cpp), and the check fails the build if a variable is outside them.
src/InfoNES_Mapper.o: src/InfoNES_Mapper.cpp
	$(CXX) $(CXXFLAGS) -fno-toplevel-reorder -c $< -o $@
	tools/check_mapper_state.sh arm-none-eabi-nm $@

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

%.o: %.c
	$(GCC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(OBJS:.o=.d) $(TARGET).elf $(TARGET).zehn $(TARGET).tns

-include $(OBJS:.o=.d)
