# wince-sdk

[![built with clang-retro](https://clang-retro.github.io/assets/brand/badges/built-with.svg)](https://clang-retro.github.io/)

The Windows CE SDK builds sysroots for clang from
[clang-retro/llvm](https://github.com/clang-retro/llvm). The programs
operate on Windows CE 5.0 and later and on Windows Mobile 5 and later.
The SDK supports ARM (ARMv4T and later), x86, MIPS (MIPSII and
later) and SuperH (SH-3 and SH-4). The C library is
[picolibc](https://github.com/clang-retro/picolibc), so programs import
only `coredll.dll`.

All of the files are redistributable. The SDK does not use files from
Microsoft's SDKs or from Windows CE images.

## Quick start

```sh
TC=$HOME/.local/opt/clang-retro
BIN=$TC/bin LLVM_SRC=llvm MINGW_SRC=mingw-w64 PICOLIBC_SRC=picolibc \
  sh build-sysroot.sh wince-arm $TC/sysroots/wince-arm
cp cfg/wince-arm.cfg $TC/bin/
clang --config=wince-arm.cfg -Os hello.c -o hello.exe
```

To start a CMake project, use the [CMake template](https://github.com/clang-retro/cmake-template):

```sh
cmake -B build -DCLANG_RETRO_TARGET=wince-arm
cmake --build build
```

Refer to [Start a CMake project](docs/cmake.md).

## Documentation

- [Building the sysroot](docs/sysroot.md)
- [Writing programs](docs/programs.md)
- [The ABI](docs/abi.md)
- [Testing with cerun](docs/testing.md)
- [Redistributing](NOTICE.md)

## License

The SDK is under the Apache License v2.0 with LLVM Exceptions. Refer to
[LICENSE](LICENSE) and [NOTICE.md](NOTICE.md).
