#!/bin/bash
# tools/check_mapper_state.sh NM OBJECT
# Every variable of InfoNES_Mapper's object (bss) has to lie between MapperStateBegin and MapperStateEnd: that
# range is what a state file keeps of the mapper (src/NES_State.cpp). Fails the build if one does not.
set -u
"$1" -n "$2" | awk '
    $2 ~ /^[bB]$/ { if (first == "") first = $3; last = $3; n++ }
    END {
        if (first != "MapperStateBegin" || last != "MapperStateEnd") {
            printf "check_mapper_state: the mapper variables are not between the marks (first %s, last %s)\n", first, last
            exit 1
        }
        printf "check_mapper_state: %d variables between the marks\n", n
    }'
