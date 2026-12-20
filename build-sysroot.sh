#!/bin/sh
# Build a Windows CE sysroot for clang from clang-retro/llvm.
#
#   build-sysroot.sh NAME OUTPUT
#
#   NAME          wince-arm   Windows CE 5.0 and later, Windows Mobile 5 and
#                             later, on ARM (ARMv4T and later: ARMV4I)
#                 wince-x86   Windows CE 5.0 and later on x86 (i486 and later)
#                 wince-mips  Windows CE 5.0 and later on little-endian MIPS
#                             (MIPSII and later, software floating point)
#                 wince-sh3   Windows CE 5.0 and later on the SuperH SH-3
#                 wince-sh4   Windows CE 5.0 and later on the SuperH SH-4
#   OUTPUT        the sysroot directory
#   BIN           directory with clang, llvm-ar, llvm-ranlib, llvm-dlltool,
#                 llvm-nm and llvm-strip
#   LLVM_SRC      clang-retro/llvm checkout (for compiler-rt and the C++
#                 libraries)
#   MINGW_SRC     mingw-w64 checkout (the Windows API headers only)
#   PICOLIBC_SRC  clang-retro/picolibc checkout (with libos/win32)
#   WIN32_SDK_SRC clang-retro/win32-sdk checkout (wince-mips, wince-sh3 and
#                 wince-sh4 only: the MIPS and SuperH parts of the Windows
#                 headers)
#   WORK          build directory (default: ./build-sysroot-NAME)
#
# The sysroot has:
#   include/      the mingw-w64 Windows API headers, changed for Windows CE
#                 (scripts/fix-headers-ce.sh), and picolibc's C headers
#   lib/          libcoredll.a (from defs/coredll.def), libc.a and libm.a
#                 (picolibc), libwince.a (runtime/), the compiler-rt
#                 builtins, and libc++.a, libc++abi.a and libunwind.a
#                 (scripts/build-cxx.sh)
#   include/c++/v1/  the libc++ headers
#   share/licenses/  the licences of the parts
#
# Use it with the files in cfg/ (refer to docs/sysroot.md).
set -e
name=${1:?usage: build-sysroot.sh NAME OUTPUT} out=${2:?}
: "${BIN:?set BIN}" "${LLVM_SRC:?set LLVM_SRC}" "${MINGW_SRC:?set MINGW_SRC}" \
  "${PICOLIBC_SRC:?set PICOLIBC_SRC}"
case $name in
wince-mips | wince-sh*) : "${WIN32_SDK_SRC:?set WIN32_SDK_SRC}" ;;
esac
here=$(cd "$(dirname "$0")" && pwd)
case $name in
wince-arm)
  TARGET=armv4t-pc-wince5.0-gnu CPU=armv4t MACHINE=arm-wince RTARCH=arm
  MINGW_HOST=armv7-w64-mingw32 ;;
wince-x86)
  TARGET=i486-pc-wince5.0-gnu CPU=i486 MACHINE=i386 RTARCH=i386
  MINGW_HOST=i686-w64-mingw32 ;;
wince-mips)
  TARGET=mipsel-pc-wince5.0-gnu CPU=mips2 MACHINE=r4000 RTARCH=mipsel
  MINGW_HOST=i686-w64-mingw32 ;;
# On SuperH, clang selects the CPU with -mcpu, not -march.
wince-sh3)
  TARGET=sh3-pc-wince5.0-gnu CPU=sh3 MACHINE=sh3 RTARCH=sh3
  MINGW_HOST=i686-w64-mingw32 ;;
wince-sh4)
  TARGET=sh4-pc-wince5.0-gnu CPU=sh4 MACHINE=sh4 RTARCH=sh4
  MINGW_HOST=i686-w64-mingw32 ;;
*)
  echo "build-sysroot.sh: unknown sysroot $name" >&2
  exit 1 ;;
esac
# The option that selects the CPU.
case $RTARCH in
sh*) CPUFLAG=-mcpu=$CPU ;;
*) CPUFLAG=-march=$CPU ;;
esac
WORK=${WORK:-$PWD/build-sysroot-$name}
mkdir -p "$out" "$WORK"
SYSROOT=$(cd "$out" && pwd) WORK=$(cd "$WORK" && pwd)
PATH=$BIN:$PATH
export PATH

# 1. Headers: mingw-w64's Windows API headers, without its C library
# headers, changed for Windows CE. mingw-w64's API headers include a few of
# the C library's internal headers, which stay.
rm -rf "$WORK/headers" "$SYSROOT/include"
mkdir -p "$WORK/headers"
(cd "$WORK/headers" &&
  "$MINGW_SRC/mingw-w64-headers/configure" --host=$MINGW_HOST \
    --prefix="$WORK/headers-install" --with-default-win32-winnt=0x0400 \
    >/dev/null &&
  make install >/dev/null)
cp -R "$WORK/headers-install/include" "$SYSROOT/include"
# mingw-w64 has no MIPS or SuperH headers. win32-sdk adds the MIPS part of
# winnt.h (the context and the intrinsics) for Windows NT on MIPS; CE uses
# the same part. win32-sdk also has the SuperH part for CE. This runs before
# the C library headers are removed, because the script changes some of
# them.
case $RTARCH in
mipsel) risc=mips ;;
sh*) risc=sh ;;
*) risc= ;;
esac
if [ -n "$risc" ]; then
  SYSROOT=$SYSROOT ARCH=$risc sh "$WIN32_SDK_SRC/scripts/fix-nt-risc-headers.sh"
fi
keep=" _mingw.h _mingw_mac.h _mingw_secapi.h _mingw_unicode.h _mingw_off_t.h
 _mingw_stat64.h _bsd_types.h _timeval.h corecrt.h crtdefs.h excpt.h
 vadefs.h intrin.h _mingw_stdarg.h "
keep=" $(echo $keep) "
(cd "$MINGW_SRC/mingw-w64-headers/crt" &&
  find . -type f \( -name '*.h' -o -name '*.h.in' \)) | sed 's|^\./||; s|\.in$||' |
  while read -r h; do
    case $keep in *" $h "*) continue ;; esac
    rm -f "$SYSROOT/include/$h"
  done
mkdir -p "$SYSROOT/include/wince"
cp "$here"/include/wince/*.h "$SYSROOT/include/wince/"
sh "$here/scripts/fix-headers-ce.sh" "$SYSROOT/include"

# 2. The import library of coredll.dll, from the list of its functions.
mkdir -p "$SYSROOT/lib"
llvm-dlltool -m $MACHINE -d "$here/defs/coredll.def" \
  -l "$SYSROOT/lib/libcoredll.a"

# 3. picolibc with libos/win32, which has the start-up code and the
# functions that coredll.dll does not have (libos/win32/wince.c).
cross=$WORK/cross-picolibc.txt
cat >"$cross" <<EOF
[binaries]
c = ['$BIN/clang', '--target=$TARGET', '$CPUFLAG', '-fuse-ld=lld', '-nostdlib', '-nostdlibinc', '-fno-auto-import']
ar = '$BIN/llvm-ar'
nm = '$BIN/llvm-nm'
strip = '$BIN/llvm-strip'

[host_machine]
system = 'windows'
cpu_family = '$(case $RTARCH in arm) echo arm ;; mipsel) echo mips ;; sh*) echo sh ;; *) echo x86 ;; esac)'
cpu = '$CPU'
endian = 'little'

[properties]
skip_sanity_check = true
EOF
rm -rf "$WORK/picolibc" "$WORK/picolibc-install"
meson setup "$WORK/picolibc" "$PICOLIBC_SRC" --cross-file "$cross" \
  -Dc_std=c11 -Dos-win32=true -Denable-malloc=false -Dinitfini-array=false \
  -Dmultilib=false -Dpicocrt=false -Dsemihost=false -Dtests=false \
  -Dspecsdir=none -Dposix-console=true -Dmb-capable=true -Dio-wchar=true \
  -Dio-pos-args=true -Dio-long-double=true \
  --prefix="$WORK/picolibc-install" >"$WORK/picolibc-setup.log"
ninja -C "$WORK/picolibc" install >"$WORK/picolibc-build.log"
cp -R "$WORK/picolibc-install/include/." "$SYSROOT/include/"
cp "$WORK/picolibc-install/lib/libc.a" "$WORK/picolibc-install/lib/libm.a" \
  "$SYSROOT/lib/"

# 4. compiler-rt builtins: the soft-float, division and other helpers that
# the compiler calls. They use the C headers of picolibc.
cmake -G Ninja -S "$LLVM_SRC/compiler-rt/lib/builtins" -B "$WORK/builtins" \
  -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER="$BIN/clang" -DCMAKE_ASM_COMPILER="$BIN/clang" \
  -DCMAKE_C_COMPILER_TARGET=$TARGET -DCMAKE_ASM_COMPILER_TARGET=$TARGET \
  -DCMAKE_C_FLAGS="$CPUFLAG --sysroot=$SYSROOT" \
  -DCMAKE_ASM_FLAGS="$CPUFLAG --sysroot=$SYSROOT" \
  -DCMAKE_AR="$BIN/llvm-ar" -DCMAKE_RANLIB="$BIN/llvm-ranlib" \
  -DCMAKE_NM="$BIN/llvm-nm" \
  -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY \
  -DCOMPILER_RT_DEFAULT_TARGET_ONLY=ON -DCOMPILER_RT_OS_DIR=windows \
  -DCOMPILER_RT_EXCLUDE_ATOMIC_BUILTIN=OFF \
  -DLLVM_CMAKE_DIR="$BIN/../lib/cmake/llvm" >"$WORK/builtins-setup.log"
ninja -C "$WORK/builtins" >"$WORK/builtins-build.log"
builtins=$(find "$WORK/builtins/lib" -name 'libclang_rt.builtins*.a' | head -n 1)
cp "$builtins" "$SYSROOT/lib/libclang_rt.builtins-$RTARCH.a"
# The driver links -lgcc and -lgcc_eh by default. The builtins take the place
# of libgcc; C needs nothing from libgcc_eh.
cp "$builtins" "$SYSROOT/lib/libgcc.a"
llvm-ar rc "$SYSROOT/lib/libgcc_eh.a"

# 5. libwince.a: the runtime routines that Windows CE needs and compiler-rt
# does not have (runtime/). x86 needs none of them.
rm -rf "$WORK/runtime"
mkdir -p "$WORK/runtime"
for src in "$here"/runtime/*.c; do
  case $src in
  */sync.c) case $RTARCH in arm | sh*) ;; *) continue ;; esac ;;
  esac
  clang --target=$TARGET $CPUFLAG --sysroot="$SYSROOT" -O2 -Wall \
    -ffreestanding -c "$src" -o "$WORK/runtime/$(basename "$src" .c).o"
done
rm -f "$SYSROOT/lib/libwince.a"
set -- "$WORK"/runtime/*.o
[ -f "$1" ] && llvm-ar rcs "$SYSROOT/lib/libwince.a" "$@"

# 6. The C++ libraries: libc++, libc++abi and libunwind.
WORK=$WORK/cxx BIN=$BIN LLVM_SRC=$LLVM_SRC \
  sh "$here/scripts/build-cxx.sh" "$TARGET" "$CPUFLAG" "$SYSROOT"

# 7. The licences.
mkdir -p "$SYSROOT/share/licenses/mingw-w64"
cp "$here/LICENSE" "$SYSROOT/share/licenses/wince-sdk-LICENSE"
cp "$MINGW_SRC/DISCLAIMER.PD" "$MINGW_SRC/COPYING" \
  "$SYSROOT/share/licenses/mingw-w64/"
cp "$PICOLIBC_SRC/COPYING.picolibc" "$SYSROOT/share/licenses/picolibc-COPYING"
cp "$LLVM_SRC/compiler-rt/LICENSE.TXT" "$SYSROOT/share/licenses/LLVM-LICENSE.TXT"
echo "Windows CE sysroot $name built in $SYSROOT"
