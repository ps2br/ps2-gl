#!/bin/sh
# Builds ps2gl's state machine (everything except the gsKit renderer)
# for the host and runs it against a mock renderer.
# Only needs a host C compiler and the GL/gl.h from ps2sdk-ports.
set -e

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT="$HERE/../.."
OUT="${TMPDIR:-/tmp}/ps2gl_host_test"

if [ -z "$PS2SDK" ]; then
    echo "PS2SDK must be set (GL/gl.h is taken from \$PS2SDK/ports/include)" >&2
    exit 1
fi

mkdir -p "$OUT/GL"
cp "$PS2SDK/ports/include/GL/gl.h" "$OUT/GL/"

${CC:-cc} -std=gnu11 -Wall \
    -I"$HERE/stubs" -I"$OUT" -I"$ROOT/include" \
    "$HERE/test_ps2gl.c" \
    $(ls "$ROOT"/src/*.c | grep -v '/render.c$') \
    -lm -o "$OUT/test_ps2gl"

"$OUT/test_ps2gl"
