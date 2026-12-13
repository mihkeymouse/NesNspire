# The PC test binary and the ARM speed harness (both tests/host_main.cpp + the core).
#   make -f tests/Makefile                  build/host/nes-host
#   make -f tests/Makefile build/speed/nes-arm      (build/speed/nes-arm-c: with the C++ CPU core)
#   make -f tests/Makefile build/cpudiff/cpu-diff   the two CPU cores in lockstep (tests/cpu_diff.sh runs it)
#   make -f tests/Makefile build/host/apu-test     the sound chip against a reference ( build/host/apu-test runs it )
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

# The sound chip against a reference a sample at a time ( tests/apu_test.cpp says what it checks )
build/host/apu-test: $(DEPS) tests/apu_test.cpp
	@mkdir -p build/host
	g++ -O2 -g -Isrc -Itests -w -o $@ tests/apu_test.cpp $(CORE)

build/asan/mapper-fuzz: $(DEPS) tests/mapper_fuzz.cpp
	@mkdir -p build/asan
	g++ -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -g -O1 -Isrc -Itests -w -o $@ tests/mapper_fuzz.cpp $(CORE)

# The Disk System's BIOS routines against a real BIOS ( tests/fds_diff.sh runs it; tests/fds_diff.cpp says what
# it compares ). The core is compiled with tests/fds/rw_log.h in front, which lists the writes to registers.
FDS_DEPS := $(DEPS) $(wildcard tests/fds/*.h)
build/host/fds-diff: $(FDS_DEPS) tests/fds_diff.cpp
	@mkdir -p build/host
	g++ -O2 -g -Isrc -Itests -w -include tests/fds/rw_log.h -o $@ tests/fds_diff.cpp $(CORE)

# Random calls into the BIOS' 8K with the sanitizers ( tests/fds_fuzz.sh runs it )
build/asan/fds-fuzz: $(FDS_DEPS) tests/fds_fuzz.cpp
	@mkdir -p build/asan
	g++ -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -g -O1 -Isrc -Itests -w -include tests/fds/rw_log.h -o $@ tests/fds_fuzz.cpp $(CORE)

# The ARM harness has the calculator's CPU core, src/K6502_arm.S ( -DK6502_ASM ); nes-arm-c is the same with the
# C++ core of src/K6502.cpp, to compare the two
build/speed/nes-arm: CPU := -DK6502_ASM src/K6502_arm.S
build/speed/nes-arm-c: CPU :=
build/speed/nes-arm build/speed/nes-arm-c: $(DEPS) src/K6502_arm.S
	@mkdir -p build/speed
	arm-none-eabi-gcc -marm -march=armv5te -O2 -fno-builtin -c tests/newlib_shim.c -o build/speed/newlib_shim.o
	arm-none-eabi-g++ $(ARM_FLAGS:-O3=-Os) -fno-toplevel-reorder -c src/InfoNES_Mapper.cpp -o build/speed/mapper.o
	@tools/check_mapper_state.sh arm-none-eabi-nm build/speed/mapper.o
	arm-none-eabi-g++ $(ARM_FLAGS) $(CPU_PROFILE) -specs=rdimon.specs -Wl,--gc-sections -o $@ tests/host_main.cpp $(filter-out src/InfoNES_Mapper.cpp,$(CORE)) $(CPU) build/speed/mapper.o build/speed/newlib_shim.o

# The two CPU cores in one program, each on a machine of its own ( tests/cpu_diff.sh ): the C++ one is
# compiled apart and all the symbols of its object are renamed ref_...
build/cpudiff/cpu-diff: src/K6502.cpp src/K6502.h src/K6502_arm.S tests/cpu_diff.cpp tests/cpu_diff_rw.h tests/newlib_shim.c
	@mkdir -p build/cpudiff
	arm-none-eabi-gcc -marm -march=armv5te -O2 -fno-builtin -c tests/newlib_shim.c -o build/cpudiff/newlib_shim.o
	arm-none-eabi-g++ $(ARM_FLAGS) -include tests/cpu_diff_rw.h -c src/K6502.cpp -o build/cpudiff/ref.o
	arm-none-eabi-objcopy --prefix-symbols=ref_ build/cpudiff/ref.o
	arm-none-eabi-g++ $(ARM_FLAGS) -DK6502_ASM -include tests/cpu_diff_rw.h -c src/K6502.cpp -o build/cpudiff/asm-c.o
	arm-none-eabi-g++ $(ARM_FLAGS) -specs=rdimon.specs -Wl,--gc-sections -o $@ tests/cpu_diff.cpp src/K6502_arm.S build/cpudiff/ref.o build/cpudiff/asm-c.o build/cpudiff/newlib_shim.o
