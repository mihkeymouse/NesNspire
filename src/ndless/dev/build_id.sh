#!/bin/sh
# The Makefile's build/nes_build_id.h: the commit and the time of the build for the device layer's logs
# (compat/nspire_build_id.h). Written again only when the commit changes, so nothing is rebuilt for a new minute.
out=$1
id=$(git rev-parse --short HEAD 2>/dev/null || echo unknown)
if ! grep -qs "\"$id\"" "$out"; then
  printf '#define NES_BUILD_GIT "%s"\n#define NES_BUILD_DATE "%s"\n' "$id" "$(date '+%Y-%m-%d %H:%M')" > "$out"
fi
