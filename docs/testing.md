# Testing with cerun

`cerun` runs Windows CE programs on Linux. It is not an emulator of
Windows CE. It is a small loader that supplies some functions of
`coredll.dll`. It operates under `qemu-arm` for ARM programs,
`qemu-i386` for x86 programs, `qemu-mipsel` for MIPS programs and
`qemu-sh4` for SH-3 and SH-4 programs.

## What cerun does

1. It loads the program at its image base. If it cannot, it applies the
   base relocations.
2. It binds the imports of `coredll.dll` by name. An import that cerun
   does not have gets a stub. The stub stops the program with a message.
3. It calls the entry point with the arguments of `WinMain`.

`cerun` gives these functions: files and directories, the heap,
`VirtualAlloc`, critical sections, TLS, time, code pages (UTF-8 only),
`GetStdioPathW` and `MessageBoxW`. `MessageBoxW` writes the caption and the
text to standard output.

File names start at the current directory of cerun: `\a\b.txt` is
`./a/b.txt`.

## Building cerun

```sh
sh tests/cerun/build-cerun.sh arm /tmp/cerun-arm
sh tests/cerun/build-cerun.sh i386 /tmp/cerun-i386
sh tests/cerun/build-cerun.sh sh4 /tmp/cerun-sh4
```

The script uses clang and lld of the build machine. The result is a
static Linux program. For `sh4`, the script uses `sh4-linux-gnu-gcc`
(Ubuntu package `gcc-sh4-linux-gnu`), because the clang of the build
machine has no SuperH target. Set `SH_CC` to use a different compiler.
The SH-4 version of cerun has no FPU instructions, so it also runs SH-3
programs.

## Running a program

```sh
qemu-arm /tmp/cerun-arm hello.exe arg1 arg2
```

The exit code of cerun is the exit code of the program. cerun stops with
exit code 125 if it cannot load the program.

For x86, MIPS and SuperH programs, cerun maps the kernel data page of
Windows CE at address 0x5000. `GetCurrentThreadId` and
`GetCurrentProcessId` read this page. Linux refuses this address when
`vm.mmap_min_addr` is larger than 0x5000. The default of many Linux
systems is 65536. Then cerun shows a warning, and a program that reads
the page stops with a segmentation fault. To make the address available,
do this command:

```sh
sudo sysctl -w vm.mmap_min_addr=4096
```

## The tests

`tests/run-tests.sh` compiles the programs in `tests/c/` and
`tests/cxx/`, runs them with cerun and compares the output with the
`.expected` files. It compiles the C++ programs with `clang++
-std=c++2c`. If a sysroot has no `lib/libc++.a`, the script does not
compile the C++ programs for it.

```sh
BIN=$TC/bin SYSROOTS=$TC/sysroots sh tests/run-tests.sh
```
