#!/bin/sh
# 外付けアップデーター ext/updater.bin を作る（CI の devkitARM コンテナで実行）
set -e
D="$(cd "$(dirname "$0")" && pwd)"; ROOT="$D/../../.."
OUT="$ROOT/ext"; mkdir -p "$OUT"
ARCH="-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft -marm"
INC="-I$D -I$ROOT/Includes -I$DEVKITPRO/libctru/include -I$DEVKITPRO/portlibs/3ds/include"
FLAGS="$ARCH -Os -mword-relocations -ffunction-sections -fdata-sections -fno-rtti -fno-exceptions -std=gnu++20 -D__3DS__ -Wno-psabi"
$DEVKITARM/bin/arm-none-eabi-g++ $FLAGS $INC -c "$D/start.cpp" -o "$OUT/start.o"
$DEVKITARM/bin/arm-none-eabi-g++ $FLAGS $INC -c "$D/UpdaterExt.cpp" -o "$OUT/UpdaterExt.o"
$DEVKITARM/bin/arm-none-eabi-g++ $ARCH -nostartfiles -T "$D/updater.ld" -Wl,--gc-sections,-Map,"$OUT/updater.map" \
  "$OUT/start.o" "$OUT/UpdaterExt.o" \
  -L"$ROOT/lib" -L"$DEVKITPRO/portlibs/3ds/lib" -L"$DEVKITPRO/libctru/lib" \
  -Wl,--start-group -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lz -lctru -lstdc++ -lc -lm -lgcc -lsysbase -Wl,--end-group \
  -o "$OUT/updater.elf"
$DEVKITARM/bin/arm-none-eabi-objcopy -O binary "$OUT/updater.elf" "$OUT/updater.bin"
$DEVKITARM/bin/arm-none-eabi-size "$OUT/updater.elf"
ls -l "$OUT/updater.bin"
