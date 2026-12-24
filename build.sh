#!/bin/sh
# Build with MinGW-w64: sh build.sh   (extra flags may be passed as arguments)
set -e
P=${PREFIX-x86_64-w64-mingw32-}; CXX=${CXX-${P}g++}; OUT=${OUT-TapDeck.exe}
${P}windres -I src src/app.rc -O coff -o app.res
$CXX -std=c++17 -O2 -Wall -Wextra -Wno-missing-field-initializers -Wno-cast-function-type -D_WIN32_WINNT=0x0A00 -DUNICODE -D_UNICODE "$@" src/*.cpp app.res -o "$OUT" \
  -municode -mwindows -static -s -ld3d11 -ldxgi -ld2d1 -ldwmapi -ldcomp -ldwrite -lhid -lole32 -loleaut32 -ldxva2 -luuid -lgdi32 -luser32 -lshell32 -ladvapi32
rm -f app.res
