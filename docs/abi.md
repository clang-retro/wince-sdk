# The ABI

This page gives the conventions that clang uses for the Windows CE
targets. The conventions follow the Windows CE ABI documentation from
Microsoft. Tests of calls between clang code and code from the Microsoft
compilers are not done yet.

## Target triples

The operating system part of the triple is `wince`, with the version of
Windows CE. Examples:

- `armv4t-pc-wince5.0-gnu`
- `armv5te-pc-wince6.0-gnu`
- `i486-pc-wince5.0-gnu`

The version sets `_WIN32_WCE` and `UNDER_CE` (for example, 0x500 for 5.0)
and the subsystem version of the program. Without a version, the value is
5.0.

## Predefined macros

| Macro | Value |
| --- | --- |
| `_WIN32`, `WIN32` | 1 |
| `_WIN32_WCE`, `UNDER_CE` | The version, for example `0x500` |
| `__MINGW32CE__`, `__COREDLL__` | 1 |
| `ARM`, `_ARM_` | ARM only |
| `_M_ARM` | ARM only: the architecture version, for example 4 |
| `ARMV4I`, `_ARMV4I_` | ARMv4T and later |
| `x86`, `_X86_` | x86 only |
| `_M_IX86` | x86 only: 500 |
| `MIPS`, `_MIPS_` | MIPS only |
| `_M_MRX000` | MIPS only: 4000 |
| `MIPSII` or `MIPSIV` | MIPS only: the instruction set |
| `_MIPS_FP_` | MIPS only, with `-mhard-float` |
| `SHx`, `_SHX_`, `_M_SH` | SuperH only |
| `SH3` and `_SH3_`, or `SH4` and `_SH4_` | SuperH only: the processor |

## ARM

- Arguments go in r0 to r3, then on the stack.
- 64-bit arguments have 4-byte alignment. They do not start at an
  even-numbered register.
- The stack has 4-byte alignment.
- Floating-point arguments go in integer registers (soft-float).
- A function returns a structure through a hidden pointer in r0, for all
  sizes of structure.
- In structures, `double` and `long long` have 8-byte alignment.
- r4 to r11 are callee-saved. r11 is the frame pointer in ARM code.
- The default instruction set is ARM. Thumb code can call ARM code
  (interworking) on ARMv4T and later.
- Atomic operations on ARMv4 and ARMv5 call the `__sync_*` routines of
  `libwince.a`.

These rules are the APCS of LLVM (`-mabi=apcs-gnu`), with the alignment
of the Microsoft structure layout.

## x86

- `WINAPI`, `CALLBACK`, `APIENTRY` and the COM methods use `__cdecl`.
  The headers make `__stdcall` the same as `__cdecl` on Windows CE.
- The entry point of a DLL is `_DllMainCRTStartup`.

## MIPS

- The calling convention is o32, as on Windows NT on MIPS. Arguments go
  in a0 to a3, then on the stack. The caller keeps 16 bytes of stack for
  them.
- 64-bit arguments start at an even-numbered register.
- The default is MIPSII with software floating point. For a device with
  an FPU, use `-mhard-float`. For MIPSIV, use `-march=mips4`.
- There is no `.pdata` function table. Exceptions use DWARF unwind
  tables in the `.eh_frame` section. The compiler back end can not lower
  SjLj exceptions for MIPS.

## SuperH

- Each argument uses one or more 4-byte slots, with no alignment. Slots 0
  to 3 go in r4 to r7, then on the stack. The caller keeps 16 bytes of
  stack for slots 0 to 3.
- On the SH-4, a `float` in slot 0 to 3 goes in fr4 to fr7. A `double`
  in slots 0 and 1 goes in dr4, and in slots 2 and 3 in dr6. The SH-3
  has no FPU: floating-point values go in integer registers.
- A function returns an integer of 32 bits or less in r0, a `float` in
  fr0 and (on the SH-4) a `double` in dr0. All other values return
  through a hidden pointer in slot 0.
- On the SH-4, `FPSCR.PR` is 0 (single precision) at calls.
- Atomic loads and stores are usual instructions. Read-modify-write
  atomic operations call the `__sync_*` routines of `libwince.a`.
- There is no `.pdata` function table. Exceptions use DWARF unwind
  tables (`.eh_frame`). A landing pad gets the exception pointer in r4
  and the selector in r5.
- For all the rules, refer to the clang-retro LLVM documentation
  (Windows CE on SuperH).

## Executable files

| Field | Value |
| --- | --- |
| Machine | `IMAGE_FILE_MACHINE_ARM` (0x1C0) on ARM, `IMAGE_FILE_MACHINE_I386` on x86, `IMAGE_FILE_MACHINE_R4000` (0x166) on MIPS, `IMAGE_FILE_MACHINE_SH3` (0x1A2) on SH-3, `IMAGE_FILE_MACHINE_SH4` (0x1A6) on SH-4 |
| Subsystem | `IMAGE_SUBSYSTEM_WINDOWS_CE_GUI` (9) |
| Subsystem version | The version of the triple |
| Image base of programs | 0x10000 |

Calls to `coredll.dll` go through import thunks. On ARM, the thunk is
`ldr ip, [pc]`, `ldr pc, [ip]` and the address of the import slot.

## Relocations

On ARM, the object files have these relocations:

| Relocation | Use |
| --- | --- |
| `IMAGE_REL_ARM_ADDR32` | 32-bit addresses |
| `IMAGE_REL_ARM_BRANCH24` | `BL` and `B` in ARM code |
| `IMAGE_REL_ARM_MOV32A` | `MOVW` and `MOVT` in ARM code (ARMv6T2 and later) |
| `IMAGE_REL_ARM_REL32`, `IMAGE_REL_ARM_SECREL`, `IMAGE_REL_ARM_SECTION` | Debug information |

The linker writes `IMAGE_REL_BASED_HIGHLOW` and
`IMAGE_REL_BASED_ARM_MOV32A` base relocations.
