# wince-sdk

[![built with clang-retro](https://clang-retro.github.io/assets/brand/badges/built-with.svg)](https://clang-retro.github.io/)

The Windows CE SDK lets you make programs for Windows CE 5.0 and later
and for Windows Mobile 5 and later, with clang from
[clang-retro/llvm](https://github.com/clang-retro/llvm). It supports ARM,
x86, MIPS and SuperH. Programs import only `coredll.dll`. You can
redistribute all of the files. The SDK does not use files from
Microsoft SDKs or from Windows CE images.

## Get started

- [Quick start](docs/quick-start.md)
- [Start a CMake project](docs/cmake.md).
- [Build the sysroot](docs/sysroot.md)

## Documentation

- [Writing programs](docs/programs.md)
- [The ABI](docs/abi.md)
- [Testing with cerun](docs/testing.md)
- [Redistributing](NOTICE.md)
- [Documentation site](https://clang-retro.github.io/wince-sdk/)

## License

The SDK is under the Apache License v2.0 with LLVM Exceptions. Refer to
[LICENSE](LICENSE) and [NOTICE.md](NOTICE.md).
