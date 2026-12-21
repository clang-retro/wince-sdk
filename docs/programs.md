# Writing programs

## Entry points

A program has `main` or `WinMain`. The start-up code of picolibc calls
`main` if the program has it. If not, the start-up code calls `WinMain`.

On Windows CE, `WinMain` gets the command line as a wide string:

```c
int WINAPI WinMain(HINSTANCE instance, HINSTANCE prev, LPWSTR cmdline,
                   int show);
```

All programs use the Windows CE subsystem. The `-mwindows` and
`-mconsole` options have no effect.

## Unicode

`coredll.dll` has only the wide (`W`) forms of the functions that take
strings. The config files define `UNICODE` and `_UNICODE`. Use the wide
forms, or the names without `A` or `W`.

The C library converts file names from the ANSI code page to wide names.
Thus `fopen` and the other C functions accept `char` names.

## Files and the current directory

Windows CE has no current directory. The C library keeps one. At start,
it is the directory of the program file. `chdir` changes it. Relative
names in the C functions use it.

A name that contains a colon, for example `COM1:`, is a device name. The
C library does not change device names.

## Standard input and output

Windows CE has no console API. The C library opens the devices that
`GetStdioPathW` gives for standard input, output and error. If a stream
has no device, its output is discarded.

## Functions that are not in coredll.dll

`include/wince/cecompat.h` gives these functions as inline functions:

| Function | Windows CE form |
| --- | --- |
| `GetCurrentProcess`, `GetCurrentThread` | Pseudo handles 0x42 and 0x41 |
| `GetCurrentProcessId`, `GetCurrentThreadId` | Read from the kernel data page |
| `SetEvent`, `ResetEvent`, `PulseEvent` | `EventModify` |
| `ExitProcess` | `TerminateProcess` of the current process |

## Thread-local variables

Windows CE does not set up TLS directories. The compiler uses emulated
TLS for the Windows CE targets. `__thread` and `thread_local` operate
through `TlsAlloc`.

## C++

The ARM, x86 and MIPS sysroots have libc++, libc++abi and libunwind
(static libraries). The config files select libc++ and link the three
libraries. Use `clang++` with the config file:

```sh
clang++ --config=wince-arm.cfg -std=c++2c -Os hello.cpp -o hello.exe
```

The libraries support C++26 (`-std=c++2c`) where libc++ has the feature.
The test program (`tests/cxx/cxx26.cpp`) uses exceptions, RTTI,
`std::format`, ranges, coroutines, `std::flat_map`, `std::expected` and
`std::mdspan`. `std::thread` and the mutexes use the thread functions of
`coredll.dll`.

The exception model changes with the processor:

| Processor | Exceptions | Unwind tables |
| --- | --- | --- |
| ARM, x86 | setjmp/longjmp (SjLj) | None |
| MIPS, SuperH | DWARF | `.eh_frame` |

Windows CE has no list of the loaded modules. Thus on MIPS and SuperH, libunwind
finds the unwind tables through the `__eh_frame_start` and
`__eh_frame_end` symbols. The linker (`ld.lld`) defines them at the
start and the end of the `.eh_frame` section of the program.

