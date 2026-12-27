# Quick start

1. Build the sysroot for ARM, and put its configuration file in the
   directory of clang:

    ```sh
    TC=$HOME/.local/opt/clang-retro
    BIN=$TC/bin LLVM_SRC=llvm MINGW_SRC=mingw-w64 PICOLIBC_SRC=picolibc \
      sh build-sysroot.sh wince-arm $TC/sysroots/wince-arm
    cp cfg/wince-arm.cfg $TC/bin/
    ```

2. Compile a program:

```sh
clang --config=wince-arm.cfg -Os hello.c -o hello.exe
```

For the other CPUs, refer to [Building the sysroot](sysroot.md).

To start a CMake project, use the
[CMake template](https://github.com/clang-retro/cmake-template):

```sh
cmake -B build -DCLANG_RETRO_TARGET=wince-arm
cmake --build build
```

Refer to [Start a CMake project](cmake.md).
