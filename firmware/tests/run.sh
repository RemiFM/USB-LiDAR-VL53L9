#!/bin/sh
# Tests the firmware update logic on a computer. Needs gcc.
# An update file from tools/make_update.py can be given to check that the board would take it.
set -e
cd "$(dirname "$0")"
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
gcc -std=c11 -g -Wall -Wextra -fsanitize=address,undefined -I../app -o "$out/test" test_update.c ../app/crc32.c
"$out/test"
[ -z "$1" ] || "$out/test" "$1"
