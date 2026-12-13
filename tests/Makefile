# The PC test binary and the ARM speed harness (both tests/host_main.cpp + the core).
#   make -f tests/Makefile                  build/host/nes-host
#   make -f tests/Makefile build/speed/nes-arm
#   make -f tests/Makefile build/asan/nes-host     the same binary under AddressSanitizer + UBSan
#   make -f tests/Makefile build/asan/mapper-fuzz  the mapper fuzzer (tests/mapper_fuzz.sh runs it)
CORE := src/InfoNES.cpp src/InfoNES_Mapper.cpp src/InfoNES_pAPU.cpp src/K6502.cpp
DEPS := $(CORE) $(wildcard src/*.h src/mapper/*.cpp) tests/host_main.cpp
ARM_FLAGS := -marm -march=armv5te -mtune=arm926ej-s -O3 -Isrc -w -fno-exceptions -fno-rtti

build/host/nes-host: $(DEPS)
	@mkdir -p build/host
	g++ -O2 -g -Isrc -w -o $@ tests/host_main.cpp $(CORE)

build/asan/nes-host: $(DEPS)
	@mkdir -p build/asan
	g++ -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -g -O1 -Isrc -w -o $@ tests/host_main.cpp $(CORE)

build/asan/mapper-fuzz: $(DEPS) tests/mapper_fuzz.cpp
	@mkdir -p build/asan
	g++ -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -g -O1 -Isrc -Itests -w -o $@ tests/mapper_fuzz.cpp $(CORE)

build/speed/nes-arm: $(DEPS)
	@mkdir -p build/speed
	arm-none-eabi-gcc -marm -march=armv5te -O2 -fno-builtin -c tests/newlib_shim.c -o build/speed/newlib_shim.o
	arm-none-eabi-g++ $(ARM_FLAGS) -specs=rdimon.specs -Wl,--gc-sections -o $@ tests/host_main.cpp $(CORE) build/speed/newlib_shim.o
