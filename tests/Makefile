# The PC test binary and the ARM speed harness (both tests/host_main.cpp + the core).
#   make -f tests/Makefile                  build/host/nes-host
#   make -f tests/Makefile build/speed/nes-arm
#   make -f tests/Makefile build/asan/nes-host     the same binary under AddressSanitizer + UBSan
#   make -f tests/Makefile build/asan/mapper-fuzz  the mapper fuzzer (tests/mapper_fuzz.sh runs it)
CORE := src/InfoNES.cpp src/InfoNES_Mapper.cpp src/InfoNES_pAPU.cpp src/K6502.cpp src/NES_Video.cpp src/NES_State.cpp
DEPS := $(CORE) $(wildcard src/*.h src/mapper/*.cpp) tests/host_main.cpp
ARM_FLAGS := -marm -march=armv5te -mtune=arm926ej-s -O3 -Isrc -w -fno-exceptions -fno-rtti

# InfoNES_Mapper.cpp's variables stay in the order written (a state file keeps what lies between its two marks)
build/host/nes-host: $(DEPS)
	@mkdir -p build/host
	g++ -O2 -g -Isrc -w -fno-toplevel-reorder -c src/InfoNES_Mapper.cpp -o build/host/mapper.o
	@tools/check_mapper_state.sh nm build/host/mapper.o
	g++ -O2 -g -Isrc -w -o $@ tests/host_main.cpp $(filter-out src/InfoNES_Mapper.cpp,$(CORE)) build/host/mapper.o

# The same without the background row cache (tests/rowcache.sh)
build/norow/nes-host: $(DEPS)
	@mkdir -p build/norow
	g++ -O2 -g -Isrc -w -fno-toplevel-reorder -c src/InfoNES_Mapper.cpp -o build/norow/mapper.o
	g++ -O2 -g -Isrc -w -DNES_BG_ROW_CACHE=0 -o $@ tests/host_main.cpp $(filter-out src/InfoNES_Mapper.cpp,$(CORE)) build/norow/mapper.o

build/asan/nes-host: $(DEPS)
	@mkdir -p build/asan
	g++ -g -O1 -Isrc -w -fno-toplevel-reorder -c src/InfoNES_Mapper.cpp -o build/asan/mapper-plain.o
	g++ -g -O1 -Isrc -w -c src/NES_State.cpp -o build/asan/state-plain.o
	g++ -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -g -O1 -Isrc -w -o $@ tests/host_main.cpp $(filter-out src/InfoNES_Mapper.cpp src/NES_State.cpp,$(CORE)) build/asan/mapper-plain.o build/asan/state-plain.o

build/asan/mapper-fuzz: $(DEPS) tests/mapper_fuzz.cpp
	@mkdir -p build/asan
	g++ -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -g -O1 -Isrc -Itests -w -o $@ tests/mapper_fuzz.cpp $(CORE)

build/speed/nes-arm: $(DEPS)
	@mkdir -p build/speed
	arm-none-eabi-gcc -marm -march=armv5te -O2 -fno-builtin -c tests/newlib_shim.c -o build/speed/newlib_shim.o
	arm-none-eabi-g++ $(ARM_FLAGS) -fno-toplevel-reorder -c src/InfoNES_Mapper.cpp -o build/speed/mapper.o
	@tools/check_mapper_state.sh arm-none-eabi-nm build/speed/mapper.o
	arm-none-eabi-g++ $(ARM_FLAGS) -specs=rdimon.specs -Wl,--gc-sections -o $@ tests/host_main.cpp $(filter-out src/InfoNES_Mapper.cpp,$(CORE)) build/speed/mapper.o build/speed/newlib_shim.o
