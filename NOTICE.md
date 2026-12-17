# What the Windows CE SDK is made of

You can redistribute all of the files in the sysroots that this repository
builds. No file comes from Microsoft's SDKs or from Windows CE images.

| Part | Where it is | From | Licence |
| --- | --- | --- | --- |
| Build scripts, config files, `cerun` | `bin/*.cfg` | clang-retro/wince-sdk | Apache-2.0 WITH LLVM-exception (`wince-sdk-LICENSE`) |
| Windows API headers | `include/` | mingw-w64, changed by `scripts/fix-headers-ce.sh` | Mostly public domain (`mingw-w64/DISCLAIMER.PD`); some files have their own notices (`mingw-w64/COPYING`) |
| Windows CE API header | `include/wince/cecompat.h` | clang-retro/wince-sdk, written from the Windows CE API documentation | Apache-2.0 WITH LLVM-exception |
| Import library of `coredll.dll` | `lib/libcoredll.a` | clang-retro/wince-sdk (`defs/coredll.def`): function names from the Windows CE API documentation | Apache-2.0 WITH LLVM-exception |
| Atomic routines | `lib/libwince.a` | clang-retro/wince-sdk (`runtime/`) | Apache-2.0 WITH LLVM-exception |
| Compiler builtins | `lib/libclang_rt.builtins-*.a`, `lib/libgcc.a` | LLVM compiler-rt | Apache 2.0 with LLVM exception (`LLVM-LICENSE.TXT`) |
| C library and start-up code | `lib/libc.a`, `lib/libm.a`, the C headers in `include/` | picolibc | BSD-style licences (`picolibc-COPYING`) |

The licence files are in `share/licenses/` of each sysroot. Keep them with
the sysroot when you pass it on. Programs link only picolibc, compiler-rt
and `libwince.a`. compiler-rt and `libwince.a` need no notice in programs,
because of the LLVM exception. picolibc asks for its notices with programs
in binary form.
