#!/bin/sh
# The engine's assembly is written for Mach-O (Apple's assembler). This turns a
# file into the same code for ELF (Android), so upstream's .S files are used as
# they are: C symbols lose their leading underscore, and Mach-O's page
# relocations become ELF's.
#   adrp x0, _sym@PAGE         ->  adrp x0, sym
#   add x0, x0, _sym@PAGEOFF   ->  add x0, x0, :lo12:sym
#   _\name\()_end:  (in a macro) ->  \name\()_end:
# usage: macho2elf.sh IN OUT
set -e
sed -E \
    -e 's/(^|[^A-Za-z0-9_.$])_([A-Za-z][A-Za-z0-9_]*)@PAGEOFF/\1:lo12:\2/g' \
    -e 's/(^|[^A-Za-z0-9_.$])_([A-Za-z][A-Za-z0-9_]*)@PAGE/\1\2/g' \
    -e 's/([A-Za-z_][A-Za-z0-9_]*)@PAGEOFF/:lo12:\1/g' \
    -e 's/([A-Za-z_][A-Za-z0-9_]*)@PAGE/\1/g' \
    -e 's/(^|[^A-Za-z0-9_.$)])_([A-Za-z][A-Za-z0-9_]*)/\1\2/g' \
    -e 's/(^|[^A-Za-z0-9_.$)])_(\\)/\1\2/g' \
    "$1" > "$2.tmp"
mv "$2.tmp" "$2"
