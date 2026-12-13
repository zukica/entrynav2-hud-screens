#!/bin/sh
# Copyright (c) 2026 DeathWalkeR
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Builds the plugin with the iDrive's own compiler generation: GCC 4.7 of Ubuntu 12.10 (arm-linux-gnueabihf), as
# Jiraiya43's EntryNav2 Android Auto (toolchain/Dockerfile there), against link-only stubs of the HMI's two framework
# libraries (his toolchain/make-sdk-stubs.sh and sdk.symbols, in SDK). Usage: build.sh SDK OUT
set -eu
SDK=$1
OUT=$2
F="-std=gnu++0x -O2 -Wall -Wextra -Werror -fstack-protector -march=armv7-a -mfpu=neon -mfloat-abi=hard -D_FORTIFY_SOURCE=2"
mkdir -p "$OUT"
for f in hud_app bmw_framework app_log; do
    arm-linux-gnueabihf-g++ $F -fPIC -fvisibility=hidden -fvisibility-inlines-hidden -c $f.cpp -o "$OUT/$f.o"
done
O="$OUT/hud_app.o $OUT/bmw_framework.o $OUT/app_log.o"
# every symbol it takes from the HMI is one Jiraiya43's plugin takes too (resolved against the stubs)
arm-linux-gnueabihf-g++ $F -fPIC -shared -Wl,-z,defs $O -o "$OUT/check.so" -L"$SDK/opt/hmi/lib" \
    -l:libAppFramework.A.so -l:libCoreFramework.A.so -lpthread -ldl -lrt
rm -f "$OUT/check.so"
arm-linux-gnueabihf-g++ $F -fPIC -shared -Wl,-soname,libEntryHud.so $O -o "$OUT/libEntryHud.so" \
    -Wl,-z,relro,-z,now -Wl,--allow-shlib-undefined -L"$SDK/opt/hmi/lib" \
    -l:libAppFramework.A.so -l:libCoreFramework.A.so -lpthread -lrt -ldl
arm-linux-gnueabihf-strip --strip-unneeded "$OUT/libEntryHud.so"
echo "$OUT/libEntryHud.so"
