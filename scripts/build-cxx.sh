#!/bin/sh
# Add libc++, libc++abi and libunwind to a Windows CE sysroot that
# build-sysroot.sh made. The libraries are static and use picolibc as the C
# library.
#
#   build-cxx.sh TARGET CPUFLAG SYSROOT
#
#   TARGET    the target triple of the sysroot (for example
#             armv4t-pc-wince5.0-gnu)
#   CPUFLAG   the CPU option (for example -march=armv4t or -mcpu=sh4)
#   SYSROOT   the sysroot directory
#   BIN       directory with clang, llvm-ar, llvm-ranlib and llvm-nm
#   LLVM_SRC  clang-retro/llvm checkout (runtimes, libcxx, libcxxabi and
#             libunwind)
#   WORK      build directory (default: ./build-cxx-TARGET)
#
# Exceptions: on ARM and x86 the compiler uses setjmp/longjmp (SjLj)
# exceptions, and libunwind has the SjLj functions. On MIPS and SuperH it
# uses DWARF unwind tables. libunwind is then built as for bare metal: the
# linker gives the bounds of the .eh_frame section (__eh_frame_start and
# __eh_frame_end), because Windows CE has no list of the loaded modules.
#
# Threads use the Win32 thread functions of coredll.dll. Thread-local
# variables use emulated TLS, the default of the Windows CE targets.
set -e
target=${1:?usage: build-cxx.sh TARGET CPUFLAG SYSROOT} cpuflag=${2:?} \
  sysroot=${3:?}
: "${BIN:?set BIN}" "${LLVM_SRC:?set LLVM_SRC}"
WORK=${WORK:-$PWD/build-cxx-$target}
mkdir -p "$WORK"
WORK=$(cd "$WORK" && pwd) sysroot=$(cd "$sysroot" && pwd)

flags="$cpuflag --sysroot=$sysroot"
baremetal=OFF
case $target in
mips* | sh*) baremetal=ON ;;
esac

# The libraries can't be linked into test programs before the sysroot has
# them, so CMake only compiles its checks. clang turns sized deallocation
# off for MinGW, but libc++'s memory_resource.cpp calls the sized aligned
# operator delete.
cmake -G Ninja -S "$LLVM_SRC/runtimes" -B "$WORK" -Wno-dev \
  -DLLVM_ENABLE_RUNTIMES="libunwind;libcxxabi;libcxx" \
  -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$sysroot" \
  -DCMAKE_C_COMPILER="$BIN/clang" -DCMAKE_CXX_COMPILER="$BIN/clang++" \
  -DCMAKE_ASM_COMPILER="$BIN/clang" \
  -DCMAKE_C_COMPILER_TARGET="$target" -DCMAKE_CXX_COMPILER_TARGET="$target" \
  -DCMAKE_ASM_COMPILER_TARGET="$target" \
  -DCMAKE_C_FLAGS="$flags" -DCMAKE_CXX_FLAGS="$flags -fsized-deallocation" \
  -DCMAKE_ASM_FLAGS="$flags" \
  -DCMAKE_C_COMPILER_WORKS=TRUE -DCMAKE_CXX_COMPILER_WORKS=TRUE \
  -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY \
  -DCMAKE_AR="$BIN/llvm-ar" -DCMAKE_RANLIB="$BIN/llvm-ranlib" \
  -DCMAKE_NM="$BIN/llvm-nm" \
  -DRUNTIMES_USE_LIBC=picolibc \
  -DLIBUNWIND_USE_COMPILER_RT=ON -DLIBUNWIND_ENABLE_SHARED=OFF \
  -DLIBUNWIND_IS_BAREMETAL=$baremetal \
  -DLIBCXXABI_USE_COMPILER_RT=ON -DLIBCXXABI_USE_LLVM_UNWINDER=ON \
  -DLIBCXXABI_ENABLE_SHARED=OFF -DLIBCXXABI_LIBDIR_SUFFIX="" \
  -DLIBCXX_USE_COMPILER_RT=ON -DLIBCXX_ENABLE_SHARED=OFF \
  -DLIBCXX_CXX_ABI=libcxxabi -DLIBCXX_ENABLE_STATIC_ABI_LIBRARY=ON \
  -DLIBCXX_HAS_WIN32_THREAD_API=ON -DLIBCXX_LIBDIR_SUFFIX="" \
  -DLIBCXX_INCLUDE_TESTS=OFF -DLIBCXX_INCLUDE_BENCHMARKS=OFF \
  -DLIBCXX_INSTALL_MODULES=OFF -DLIBCXX_ENABLE_ABI_LINKER_SCRIPT=OFF \
  >"$WORK/cmake.log"
ninja -C "$WORK" >"$WORK/build.log"
ninja -C "$WORK" install >/dev/null

# The licence of the libraries.
mkdir -p "$sysroot/share/licenses"
cp "$LLVM_SRC/libcxx/LICENSE.TXT" "$sysroot/share/licenses/libcxx-LICENSE.TXT"
echo "libc++ installed in $sysroot"
