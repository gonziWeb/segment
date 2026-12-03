#!/bin/sh
# SLOOPBOX build.
#   ./build.sh native   -> build/sloopbox         (this PC, for testing; needs libSDL2-2.0.so.0)
#   ./build.sh r36s     -> build/aarch64/sloopbox (ArkOS on the R36S; needs zig: pip install ziglang)
# Sources: src/ (SLOOPBOX), third_party/sloop (the SLOOP engine), third_party/amb1 (AMB-1's engine),
# third_party/melodee (Melodee's engines: src/mel_bridge.c).
set -e
cd "$(dirname "$0")"
T=third_party
SDLINC=${SDLINC:-/home/claude/deps/sdl2/include}
SFLAGS="-O2 -fwrapv -fno-strict-aliasing -w -I$T/sloop/gen -I$T/sloop/src -I$T/sloop/hal -I$T/grimm -I$T/x0x -Isrc -I$SDLINC -D_REENTRANT"
AFLAGS="-O2 -w -I$T/amb1"

objs() {   # $1 = compiler command, $2 = out dir, $3 = extra flags
    mkdir -p "$2"
    $1 $SFLAGS $3 -DSB_API_NAME=sb_api_0 -DSB_TAG=i0 -c src/sb_inst.c -o "$2/sb_inst0.o" &
    $1 $AFLAGS $3 -c $T/amb1/amb.c -o "$2/amb.o" &
    $1 $AFLAGS $3 -c src/amb_bridge.c -o "$2/amb_bridge.o" &
    $1 -O2 -w -I$T/tonitor -Isrc $3 -c src/tn_bridge.c -o "$2/tn_bridge.o" &
    $1 -O2 -fwrapv -fno-strict-aliasing -w -I$T/hortator/src -I$T/hortator/hal -Isrc $3 -c src/hz_bridge.c -o "$2/hz_bridge.o" &
    $1 -O2 -w -Isrc $3 -c src/smp_load.c -o "$2/smp_load.o" &
    $1 -O2 -w -I$T/x0x $3 -c $T/x0x/bass303.c -o "$2/x0x_303.o" &
    $1 -O2 -fwrapv -fno-strict-aliasing -w -I$T/fm106 -Isrc $3 -c src/fm106_bridge.c -o "$2/fm106_bridge.o" &
    $1 -O2 -fwrapv -fno-strict-aliasing -w -DNPART=8 -DNMIDI=0 -DMELODEE_BLE=0 -DMELODEE_USB_HOST=0 -I$T/melodee/gen -I$T/melodee/src -Isrc $3 -c src/mel_bridge.c -o "$2/mel_bridge.o" &
    $1 $SFLAGS $3 -c src/main.c -o "$2/main.o" &
    wait
    for o in sb_inst0 amb amb_bridge tn_bridge hz_bridge smp_load mel_bridge x0x_303 fm106_bridge main; do [ -f "$2/$o.o" ] || { echo "missing $o.o"; exit 1; }; done
}

case "${1:-native}" in
native)
    rm -f build/obj/*.o
    objs clang build/obj ""
    clang build/obj/*.o -o build/sloopbox ${SDLLIB:-/usr/lib/x86_64-linux-gnu/libSDL2-2.0.so.0} -lm -lpthread
    ;;
r36s)
    [ -f build/sloopbox ] || "$0" native
    ZIG="python3 -m ziglang"
    TGT=aarch64-linux-gnu.2.27
    D=build/aarch64
    mkdir -p $D/stub
    rm -f $D/obj/*.o
    # a link stub of libSDL2-2.0.so.0 exporting what SLOOPBOX calls (ArkOS provides the real one)
    syms=$(nm -D --undefined-only build/sloopbox | awk '{print $2}' | grep '^SDL_' | sed 's/@.*//' | sort -u)
    : > $D/stub/sdl_stub.c
    for s in $syms; do echo "void $s(void) {}" >> $D/stub/sdl_stub.c; done
    $ZIG cc -target $TGT -shared -fPIC -Wl,-soname,libSDL2-2.0.so.0 $D/stub/sdl_stub.c -o $D/stub/libSDL2-2.0.so.0
    ln -sf libSDL2-2.0.so.0 $D/stub/libSDL2.so
    objs "$ZIG cc -target $TGT" $D/obj "-mcpu=cortex_a35"
    $ZIG cc -target $TGT $D/obj/*.o -o $D/sloopbox -L$D/stub -lSDL2 -lm -lpthread -s
    ;;
esac
echo built
