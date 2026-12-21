#!/bin/sh
# Compile the programs in tests/c/ (C) and tests/cxx/ (C++26) for each
# Windows CE sysroot, run them with cerun under qemu-user, and compare the
# output with the .expected files. A sysroot without libc++ skips the C++
# tests.
#
#   BIN       directory with the clang-retro clang (and the cfg files)
#   SYSROOTS  directory with the sysroots (default: $BIN/../sysroots)
#   ARCHS     the sysroots to test: arm, x86, mips, sh3 and sh4
#             (default: "arm")
#   OUT       output directory (default: ./tests-out)
#
# The exit code is the number of failed tests.
set -e
: "${BIN:?set BIN}"
here=$(cd "$(dirname "$0")" && pwd)
SYSROOTS=${SYSROOTS:-$BIN/../sysroots}
ARCHS=${ARCHS:-arm}
OUT=${OUT:-$PWD/tests-out}
mkdir -p "$OUT"
failed=0

for arch in $ARCHS; do
  case $arch in
  arm) qemu=qemu-arm cerun_arch=arm ;;
  x86) qemu=qemu-i386 cerun_arch=i386 ;;
  mips) qemu=qemu-mipsel cerun_arch=mipsel ;;
  # qemu-sh4 runs SH-3 code too. cerun has no FPU code.
  sh3 | sh4) qemu=qemu-sh4 cerun_arch=sh4 ;;
  *) echo "unknown arch $arch" >&2; exit 1 ;;
  esac
  sh "$here/cerun/build-cerun.sh" $cerun_arch "$OUT/cerun-$arch"
  for src in "$here"/c/*.c "$here"/cxx/*.cpp; do
    case $src in
    *.cpp)
      t=$(basename "$src" .cpp) cc="$BIN/clang++" std=-std=c++2c
      if [ ! -f "$SYSROOTS/wince-$arch/lib/libc++.a" ]; then
        echo "SKIP $t ($arch): no libc++"
        continue
      fi
      ;;
    *) t=$(basename "$src" .c) cc="$BIN/clang" std= ;;
    esac
    dir=$(dirname "$src")
    exe=$OUT/$t-$arch.exe
    if ! "$cc" --config="$here/../cfg/wince-$arch.cfg" \
        --sysroot="$SYSROOTS/wince-$arch" -Os -Wall $std "$src" -o "$exe" \
        2>"$OUT/$t-$arch.log"; then
      echo "FAIL $t ($arch): compile"
      cat "$OUT/$t-$arch.log"
      failed=$((failed + 1))
      continue
    fi
    # The arguments, with the quotes of the shell.
    set --
    [ -f "$dir/$t.args" ] && eval "set -- $(cat "$dir/$t.args")"
    # The tests run in the output directory, which cerun maps to "\". The
    # output is standard output; the messages of cerun go to the .err file.
    status=0
    (cd "$OUT" && $qemu "$OUT/cerun-$arch" "$exe" "$@") >"$OUT/$t-$arch.out" \
      2>"$OUT/$t-$arch.err" || status=$?
    if [ $status -ne 0 ]; then
      echo "FAIL $t ($arch): exit code $status"
      cat "$OUT/$t-$arch.out" "$OUT/$t-$arch.err"
      if [ $status -ge 128 ]; then
        # A signal stopped the program. Run it again with the system call
        # trace of qemu, which shows the last calls and the fault address.
        echo "The last system calls of $t ($arch):"
        (cd "$OUT" && $qemu -strace "$OUT/cerun-$arch" "$exe" "$@") \
          >"$OUT/$t-$arch.strace" 2>&1 || :
        head -n 12 "$OUT/$t-$arch.strace"
        echo ...
        tail -n 30 "$OUT/$t-$arch.strace"
      fi
      failed=$((failed + 1))
    # Standard output is in text mode, with CR LF line ends.
    elif ! tr -d '\r' <"$OUT/$t-$arch.out" | diff -u "$dir/$t.expected" -; then
      echo "FAIL $t ($arch): output"
      failed=$((failed + 1))
    else
      echo "PASS $t ($arch)"
    fi
  done
done
exit $failed
