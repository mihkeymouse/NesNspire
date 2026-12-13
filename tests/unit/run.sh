#!/bin/bash
# The unit tests: every tests/unit/*_test.c and *_test.cpp built with the sanitizers and run (tests/unit/unit.h
# says how a test file is written).
#   tests/unit/run.sh            all of them
#   tests/unit/run.sh NAME ...   only NAME_test
# The last line is "unit: N test programs, all passed" or names the ones that failed (exit 1).
set -u
cd "$(dirname "$0")/../.."
B=build/unit
mkdir -p $B
SAN="-fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer"
failed=""
count=0
for t in tests/unit/*_test.c tests/unit/*_test.cpp; do
    [ -e "$t" ] || continue
    name=$(basename "$t"); name=${name%_test.*}
    if [ $# -gt 0 ]; then case " $* " in *" $name "*) ;; *) continue ;; esac; fi
    count=$((count + 1))
    sources=$(sed -n 's|^// unit-sources: *||p' "$t" | tr '\n' ' ')
    plain=$(sed -n 's|^// unit-plain-sources: *||p' "$t" | tr '\n' ' ')
    flags=$(sed -n 's|^// unit-flags: *||p' "$t" | tr '\n' ' ')
    # (a test with any C++ in it is linked as C++; C sources are compiled as C either way)
    cc=gcc; case "$t $sources $plain" in *.cpp*) cc=g++ ;; esac
    objs=""
    ok=1
    for s in $t $sources $plain; do
        o=$B/$name-$(echo "$s" | tr '/.' '__').o
        case " $plain " in *" $s "*)
            # (read and written as one block of memory: no sanitizer, the variables in the file's order)
            g++ -O1 -g -w -fno-toplevel-reorder -Isrc -Itests/unit $flags -c "$s" -o "$o" || ok=0
            objs="$objs $o"; continue ;;
        esac
        case $s in
            *.cpp) g++ -O1 -g $SAN -w -Isrc -Itests/unit $flags -c "$s" -o "$o" || ok=0 ;;
            *)     gcc -std=gnu99 -O1 -g $SAN -Wall -Isrc -Itests/unit $flags -c "$s" -o "$o" || ok=0 ;;
        esac
        objs="$objs $o"
    done
    libs=$(echo " $flags" | grep -o ' -l[a-z0-9_]*' | tr '\n' ' ')
    [ $ok = 1 ] && $cc $SAN -o $B/$name $objs $libs || ok=0
    if [ $ok = 1 ] && out=$($B/$name 2>&1); then
        echo "unit: $name: $out"
    else
        echo "unit: $name: FAILED"; [ $ok = 1 ] && echo "$out" | head -20
        failed="$failed $name"
    fi
done
if [ -n "$failed" ]; then echo "unit: failed:$failed"; exit 1; fi
echo "unit: $count test programs, all passed"
