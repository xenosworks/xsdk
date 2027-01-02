#!/bin/sh
# Builds each demo twice, as build/accuracy/<demo>_before.xex against the SDK as it was before the fixes and
# <demo>_after.xex against this checkout's. Run make first, then from anywhere: sh samples/accuracy/build.sh.
set -eu
cd "$(dirname "$0")/../.."
# The last commit before the fixes.
BEFORE=6fc9217
JOBS=${JOBS:-2}
root=$PWD
out=$root/build/accuracy
old=$out/sdk_before

if [ ! -f "$old/build/libxsdk.a" ] || [ ! -f "$old/build/host/libxsc.so" ]; then
	mkdir -p "$old"
	git archive "$BEFORE" | tar -x -C "$old"
	make -C "$old" -j"$JOBS" build/libxsdk.a build/host/libxsc.so
fi
build_demos()
{
	cmake -S samples/accuracy -B "$out/$1" -G Ninja -DDEMO_BUILD="$1" -DCMAKE_TOOLCHAIN_FILE="$2/cmake/xsdk.cmake"
	cmake --build "$out/$1" -j"$JOBS"
	cp "$out/$1"/*_"$1".xex "$out/"
}
build_demos before "$old"
build_demos after "$root"
cp "$out/after/two_colours.xex" "$out/"
ls "$out"/*.xex
