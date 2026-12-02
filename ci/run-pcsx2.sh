#!/bin/sh
# Runs a PS2 ELF on PCSX2 (software renderer, virtual X display) and saves
# a screenshot of the emulator window.
#
# usage: ci/run-pcsx2.sh <elf> <screenshot.png> [seconds] [keys held at the end...]
#
# Requires: PCSX2 (env PCSX2, the extracted AppImage pcsx2-qt binary),
#           a BIOS image (env PS2_BIOS), Xvfb, xdotool and ImageMagick.
set -e

ELF=$(realpath "$1")
OUT=$(realpath -m "$2")
SECONDS_TO_RUN=${3:-20}
shift 3 2>/dev/null || shift $#

: "${PCSX2:?PCSX2 must point to the pcsx2-qt binary}"
: "${PS2_BIOS:?PS2_BIOS must point to the BIOS image}"

DATA=${PCSX2_DATA:-$(mktemp -d)}
export LANG=C.UTF-8
export DISPLAY=${DISPLAY:-:99}

if ! xdpyinfo >/dev/null 2>&1; then
    Xvfb "$DISPLAY" -screen 0 1280x1024x24 >/dev/null 2>&1 &
    sleep 2
fi

# First run creates the default configuration
INI="$DATA/PCSX2/inis/PCSX2.ini"
if [ ! -f "$INI" ]; then
    "$PCSX2" -datapath "$DATA" -testconfig >/dev/null 2>&1 || true
fi

mkdir -p "$DATA/PCSX2/bios"
cp "$PS2_BIOS" "$DATA/PCSX2/bios/"
sed -i \
    -e 's/^SetupWizardIncomplete = .*/SetupWizardIncomplete = false/' \
    -e 's/^ConfirmShutdown = .*/ConfirmShutdown = false/' \
    -e "s/^BIOS = .*/BIOS = $(basename "$PS2_BIOS")/" \
    -e 's/^Renderer = .*/Renderer = 13/' \
    -e 's/^Backend = Cubeb/Backend = Null/' \
    -e 's/^EnableEEConsole = .*/EnableEEConsole = true/' \
    -e 's/^EnableIOPConsole = .*/EnableIOPConsole = true/' \
    -e 's/^HostFs = .*/HostFs = true/' \
    "$INI"

"$PCSX2" -datapath "$DATA" -batch -fastboot -logfile "${OUT%.png}.log" -elf "$ELF" >/dev/null 2>&1 &
PID=$!

sleep "$SECONDS_TO_RUN"

# Optional keys (PCSX2 default bindings: K = Cross, arrows = D-pad, WASD = left stick)
for k in "$@"; do xdotool keydown "$k"; done
[ $# -gt 0 ] && sleep 2

import -window root "$OUT"

for k in "$@"; do xdotool keyup "$k"; done
kill "$PID" 2>/dev/null || true
sleep 2
kill -9 "$PID" 2>/dev/null || true

echo "screenshot: $OUT"
