# Building the sysroot

`build-sysroot.sh` builds one sysroot for one processor family.

| Name | Target triple | Processors | Operating systems |
| --- | --- | --- | --- |
| `wince-arm` | `armv4t-pc-wince5.0-gnu` | ARMv4T and later (ARMV4I) | Windows CE 5.0 to 7, Windows Mobile 5 to 6.5 |
| `wince-x86` | `i486-pc-wince5.0-gnu` | i486 and later | Windows CE 5.0 to 7 |
| `wince-mips` | `mipsel-pc-wince5.0-gnu` | MIPSII and later, little-endian | Windows CE 5.0 to 7 |
| `wince-sh3` | `sh3-pc-wince5.0-gnu` | SH-3 (no FPU) | Windows CE 5.0 to 6 |
| `wince-sh4` | `sh4-pc-wince5.0-gnu` | SH-4 (FPU) | Windows CE 5.0 to 6 |

## What you must have

- The clang-retro LLVM tools: `clang`, `llvm-ar`, `llvm-ranlib`,
  `llvm-dlltool`, `llvm-nm` and `llvm-strip`. Put the directory in `BIN`.
- A clang-retro/llvm checkout, for compiler-rt and the C++ libraries.
  Put it in `LLVM_SRC`. Use the commit of the LLVM tools.
- A mingw-w64 checkout, for the Windows API headers. Put it in
  `MINGW_SRC`. The script uses only the headers.
- A clang-retro/picolibc checkout. Put it in `PICOLIBC_SRC`.
- For `wince-mips`, `wince-sh3` and `wince-sh4` only: a
  clang-retro/win32-sdk checkout. Put it in `WIN32_SDK_SRC`. The script
  uses its MIPS or SuperH part of `winnt.h`, because mingw-w64 has no
  MIPS or SuperH headers.
- `cmake`, `ninja`, `meson`, `make` and `python3`.

## Procedure

1. Build the sysroot:

   ```sh
   BIN=$TC/bin LLVM_SRC=$PWD/llvm MINGW_SRC=$PWD/mingw-w64 \
     PICOLIBC_SRC=$PWD/picolibc \
     sh build-sysroot.sh wince-arm $TC/sysroots/wince-arm
   ```

2. Copy the config file to the directory of `clang`:

   ```sh
   cp cfg/wince-arm.cfg $TC/bin/
   ```

3. Compile a program:

   ```sh
   clang --config=wince-arm.cfg -Os hello.c -o hello.exe
   ```

The config file finds the sysroot at `../sysroots/wince-arm` from its own
directory.

## The steps of the script

1. The script installs the mingw-w64 API headers. It removes the C
   library headers of mingw-w64, because picolibc supplies them.
2. `scripts/fix-headers-ce.sh` changes the headers for Windows CE. Refer
   to [Writing programs](programs.md).
3. `llvm-dlltool` makes `libcoredll.a` from `defs/coredll.def`.
4. The script builds picolibc with `libos/win32`. On Windows CE,
   `libos/win32/wince.c` supplies the functions that `coredll.dll` does
   not have.
5. The script builds the compiler-rt builtins for the target. The builtins
   use the C headers of picolibc.
6. The script builds `libwince.a` from `runtime/`. On ARM and SuperH,
   this library has the `__sync_*` atomic routines.
7. `scripts/build-cxx.sh` builds libc++, libc++abi and libunwind and
   installs them in `lib/` and `include/c++/v1/`. Refer to
   [Writing programs](programs.md#c).
8. The script copies the licence files to `share/licenses/`.
