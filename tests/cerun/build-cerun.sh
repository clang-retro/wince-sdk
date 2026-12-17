#!/bin/sh
# build-cerun.sh - builds cerun, the test loader for Windows CE programs.
#
# Usage: sh build-cerun.sh ARCH OUTPUT
#   ARCH is arm, i386 or mipsel. Any clang with the target and ld.lld can
#   build cerun (it needs no C library).
#
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
set -eu
arch=$1
out=$2
here=$(cd "$(dirname "$0")" && pwd)
CC=${CC:-clang}

case $arch in
# The ARM build uses APCS, the calling convention of Windows CE.
arm) flags="--target=armv5te-unknown-linux-gnu -mabi=apcs-gnu -mfloat-abi=soft -marm" ;;
i386) flags="--target=i386-unknown-linux-gnu -march=i586" ;;
# The start-up code does not set $gp, so the MIPS build has no small data.
mipsel) flags="--target=mipsel-unknown-linux-gnu -mips2 -mno-abicalls -fno-pic -G0" ;;
*) echo "build-cerun.sh: unknown ARCH $arch" >&2; exit 2 ;;
esac

# The program is above the Windows CE address range, which starts at 0x10000.
# shellcheck disable=SC2086
$CC $flags -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic \
  -nostdlib -static -fuse-ld=lld -Wl,--image-base=0x60000000 \
  -Wl,-z,noexecstack -Wall -Wextra -o "$out" "$here/cerun.c"

if [ "$arch" = arm ]; then
  # Mark the program as EABI version 5 with soft float, so that qemu-arm and
  # Linux take the EABI system call numbers. The code inside does not depend
  # on the EABI.
  printf '\000\002\000\005' | dd of="$out" bs=1 seek=36 conv=notrunc 2>/dev/null
fi
