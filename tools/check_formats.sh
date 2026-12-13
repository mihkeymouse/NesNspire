#!/bin/bash
# tools/check_formats.sh
# The calculator program is linked with newlib's integer-only printf family (the Makefile's --defsym lines). A
# format with %f, %e, %g or %a anywhere in what is linked would then print rubbish and read its arguments wrongly:
# this looks through every string of the sources the program is made of and fails the build if one has such a
# conversion. (A format put together at run time is not seen: none is.)
set -u
cd "$(dirname "$0")/.."
# (a conversion: a % that is not half of a %%, its flags, width, precision and length, then the letter; lines
# that are comments are left out; so is a vendored library's own tests folder, which runs on the PC and is not
# linked: third_party/nspire-usbms/tests)
found=$(grep -rnP '"(?:[^"\\]|\\.)*(?<!%)(?:%%)*%[-+ 0#]*[0-9*]*(?:\.[0-9*]+)?[lLhzjt]*[fFeEgGaA](?:[^"\\]|\\.)*"' \
        --include=*.c --include=*.cpp --include=*.h --include=*.inc --exclude-dir=tests src third_party 2>/dev/null |
        grep -vP '^\S+:\d+:\s*(//|/?\*)' )
if [ -n "$found" ]; then
    echo "check_formats: a floating point format in a program linked with the integer printf:"; echo "$found"; exit 1
fi
echo "check_formats: no floating point format"
