#!/bin/bash
# Runs build/asan/mapper-fuzz (tests/mapper_fuzz.cpp) for every mapper number of MapperTable and a set of
# cartridge sizes; prints one line per failing combination (the sanitizer's or the fuzzer's own) and a total.
#   tests/mapper_fuzz.sh [seed] [calls]
set -u
cd "$(dirname "$0")/.."
make -s -f tests/Makefile build/asan/mapper-fuzz || exit 1
seed=${1:-1}; calls=${2:-100000}
mappers=$(sed -n 's/^ *{ *\([0-9]*\), *Map[0-9]*_Init *},.*/\1/p' src/InfoNES_Mapper.cpp)
out=$(mktemp -d)
run() {
    m=$1; prg=$2; chr=$3
    if ! build/asan/mapper-fuzz $m $prg $chr $seed $calls > "$out/$m-$prg-$chr.txt" 2>&1; then
        echo "mapper $m prg $prg chr $chr: $(grep -m1 -E 'FAIL|runtime error|ERROR: AddressSanitizer|SEGV' "$out/$m-$prg-$chr.txt" | cut -c1-220)"
        grep -m1 -E '^ +#[0-9]+ .*Map[0-9]+_' "$out/$m-$prg-$chr.txt" | cut -c1-160
    fi
}
n=0
for m in $mappers; do
    # PRG in 16K units, CHR in 8K units
    for size in "1 0" "1 1" "2 1" "2 0" "3 3" "8 8" "16 0" "16 16" "32 32" "64 64" "128 128"; do
        run $m $size &
        n=$((n + 1)); [ $((n % 6)) = 0 ] && wait
    done
done
wait
fails=$(grep -L '^ok mapper' "$out"/*.txt | wc -l)
echo "mapper-fuzz: $n runs, $fails failing"
rm -rf "$out"
[ "$fails" = 0 ]
