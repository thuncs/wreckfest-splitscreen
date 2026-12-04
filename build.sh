#!/usr/bin/env bash
# Build the mod with mingw-w64 (Linux cross compiler, or MSYS2 on Windows).
# Produces build/d3d11.dll (64-bit, for Wreckfest_x64.exe).
set -euo pipefail

cd "$(dirname "$0")"
mkdir -p build

CXX=${CXX:-x86_64-w64-mingw32-g++}
SRC="src/proxy.cpp src/hooks.cpp src/census.cpp src/config.cpp src/log.cpp src/engine.cpp src/swapwrap.cpp"
MH=extern/minhook
CC=${CC:-x86_64-w64-mingw32-gcc}
for f in buffer hook trampoline hde/hde64; do
    $CC -c -O2 -I$MH/include $MH/src/$f.c -o build/mh_$(basename $f).o
done

$CXX -shared -o build/d3d11.dll $SRC build/mh_*.o -I$MH/include \
    -O2 -std=c++14 \
    -fno-exceptions -fno-rtti \
    -static-libgcc -static-libstdc++ \
    -Wall -Wextra -Wno-unused-parameter \
    -luser32 -lkernel32

echo
echo "built: $(ls -la build/d3d11.dll | awk '{print $5" bytes"}')"
echo
echo "exports:"
x86_64-w64-mingw32-objdump -p build/d3d11.dll \
    | sed -n '/Export Address Table/,/^$/p' | head -20 || true
echo
echo "dll dependencies (should only be system DLLs):"
x86_64-w64-mingw32-objdump -p build/d3d11.dll | grep -i "DLL Name" || true
