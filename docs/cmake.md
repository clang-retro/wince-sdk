# Start a CMake project

The [clang-retro CMake template](https://github.com/clang-retro/cmake-template) is a blank project. You give it the name of the platform, and it builds a program for that platform.

## Make the project

1. On GitHub, open [cmake-template](https://github.com/clang-retro/cmake-template) and click **Use this template**. Or copy the repository.

2. Install clang-retro. Build the sysroot and copy its file from `cfg/` to the `bin` directory of clang, as the README tells.

3. Build:

    ```sh
    cmake -B build -DCLANG_RETRO_TARGET=wince-arm
    cmake --build build
    ```

## Platform names

Give one of these names to `CLANG_RETRO_TARGET`:

| Name |
| --- |
| `wince-arm` |
| `wince-mips` |
| `wince-sh3` |
| `wince-sh4` |
| `wince-x86` |

The template has the [list of all names](https://github.com/clang-retro/cmake-template/blob/main/docs/targets.md).

You can also write the name on the `CLANG_RETRO_TARGET` line of `CMakeLists.txt`. To change the platform, use a new build directory.

## A project that you have

Copy `cmake/clang-retro.cmake` from the template into your project. Then:

```sh
cmake -B build -DCMAKE_TOOLCHAIN_FILE=cmake/clang-retro.cmake -DCLANG_RETRO_TARGET=wince-arm
```

[How the template works](https://github.com/clang-retro/cmake-template/blob/main/docs/usage.md) tells what the toolchain file does and which settings it has.
