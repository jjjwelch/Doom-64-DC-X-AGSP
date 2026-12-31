#!/bin/bash
# run.sh BIN NAME SECONDS -- one run of a link_test.py program under qemu-arm, in $RUNS/NAME (default /dev/shm/doom/run): doom64.log, out.txt, shots/.
# INI="a=1 b=2" lines of doom64.ini; SAVE=a save folder to start from; SB_*: testsdl.c. T=n: that many lines of the output are shown.
# QEMU_LD_PREFIX: an ARM hard-float root with Mesa (Ubuntu's armhf libegl1 libegl-mesa0 libgles2 libgl1-mesa-dri unpacked).
r=${RUNS:-/dev/shm/doom/run}/$2; here=$(cd "$(dirname "$0")/../../.." && pwd)
mkdir -p "$r/shots" "$r"; find "$r/shots" "$r/save" -type f -delete 2>/dev/null; rm -f "$r/doom64.log" "$r/prof.txt"
cp "$1" "$r/doom64.arm"; ln -sfn "${DATA:-$here/data}" "$r/data"
[ -n "$SAVE" ] && mkdir -p "$r/save" && cp "$SAVE"/* "$r/save/"
{ echo "testclock=1"; for k in $INI; do echo "$k"; done; } > "$r/doom64.ini"
so=$here/build/arm/stub/libasound.so.2; src=$here/tools/arm/test/alsastub.c
[ "$so" -nt "$src" ] || python3 -m ziglang cc -target arm-linux-gnueabihf.2.29 -mcpu=cortex_a7 -O1 -w -shared -Wl,-soname,libasound.so.2 -o "$so" "$src"
cd "$r" || exit 1
export QEMU_LD_PREFIX=${QEMU_LD_PREFIX:-/root/arm/root} LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=softpipe SB_SHOTDIR=shots
timeout -s KILL "$3" qemu-arm -E LD_LIBRARY_PATH="$here/build/arm/stub" ./doom64.arm > out.txt 2>&1; echo "$2 rc $?"
{ grep -a "crash\|DROPPED\|built during\|BOUNDS\|shader:" doom64.log; grep -a "TEST:" out.txt; } | tail -"${T:-6}"
