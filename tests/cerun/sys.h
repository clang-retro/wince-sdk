/*
 * sys.h - Linux system calls for cerun, without a C library.
 *
 * cerun runs on Linux under qemu-user (or on a Linux machine with the same
 * processor). It does not link a C library, because a C library for Linux
 * uses another calling convention than Windows CE on ARM. This file has the
 * few system calls that cerun uses, for ARM (EABI), i386, MIPS (o32) and
 * SuperH.
 *
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */
#ifndef CERUN_SYS_H
#define CERUN_SYS_H

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef unsigned char u8;
typedef unsigned long long u64;
typedef long long s64;
typedef unsigned int usize;

#if defined(__arm__)
enum {
  NR_read = 3, NR_write = 4, NR_open = 5, NR_close = 6, NR_unlink = 10,
  NR_rename = 38, NR_mkdir = 39, NR_rmdir = 40, NR_munmap = 91,
  NR_mprotect = 125, NR_llseek = 140, NR_nanosleep = 162, NR_mmap2 = 192,
  NR_fstat64 = 197, NR_stat64 = 195, NR_exit_group = 248,
  NR_clock_gettime = 263, NR_ftruncate64 = 194, NR_getdents64 = 217,
};

/* Does one system call with up to six arguments (EABI: number in r7). */
static inline s32 sys6(s32 nr, s32 a, s32 b, s32 c, s32 d, s32 e, s32 f) {
  register s32 r0 __asm__("r0") = a;
  register s32 r1 __asm__("r1") = b;
  register s32 r2 __asm__("r2") = c;
  register s32 r3 __asm__("r3") = d;
  register s32 r4 __asm__("r4") = e;
  register s32 r5 __asm__("r5") = f;
  register s32 r7 __asm__("r7") = nr;
  __asm__ volatile("svc #0"
                   : "+r"(r0)
                   : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5), "r"(r7)
                   : "memory");
  return r0;
}
#elif defined(__i386__)
enum {
  NR_read = 3, NR_write = 4, NR_open = 5, NR_close = 6, NR_unlink = 10,
  NR_rename = 38, NR_mkdir = 39, NR_rmdir = 40, NR_munmap = 91,
  NR_mprotect = 125, NR_llseek = 140, NR_nanosleep = 162, NR_mmap2 = 192,
  NR_fstat64 = 197, NR_stat64 = 195, NR_exit_group = 252,
  NR_clock_gettime = 265, NR_ftruncate64 = 194, NR_getdents64 = 220,
};

/* Does one system call with up to six arguments (int 0x80). */
static inline s32 sys6(s32 nr, s32 a, s32 b, s32 c, s32 d, s32 e, s32 f) {
  s32 ret;
  /* ebp is the sixth argument; save it around the call. */
  __asm__ volatile("push %%ebp\n\t"
                   "mov %7, %%ebp\n\t"
                   "int $0x80\n\t"
                   "pop %%ebp"
                   : "=a"(ret)
                   : "0"(nr), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e), "g"(f)
                   : "memory");
  return ret;
}
#elif defined(__mips__)
enum {
  NR_read = 4003, NR_write = 4004, NR_open = 4005, NR_close = 4006,
  NR_unlink = 4010, NR_rename = 4038, NR_mkdir = 4039, NR_rmdir = 4040,
  NR_munmap = 4091, NR_mprotect = 4125, NR_llseek = 4140,
  NR_nanosleep = 4166, NR_mmap2 = 4210, NR_fstat64 = 4215, NR_stat64 = 4213,
  NR_exit_group = 4246, NR_clock_gettime = 4263, NR_ftruncate64 = 4212, NR_getdents64 = 4219,
};

/* Does one system call with up to six arguments (o32: 5 and 6 on the
   stack, error flag in a3). */
static inline s32 sys6(s32 nr, s32 a, s32 b, s32 c, s32 d, s32 e, s32 f) {
  register s32 v0 __asm__("$2") = nr;
  register s32 a0 __asm__("$4") = a;
  register s32 a1 __asm__("$5") = b;
  register s32 a2 __asm__("$6") = c;
  register s32 a3 __asm__("$7") = d;
  __asm__ volatile("addiu $sp, $sp, -32\n\t"
                   "sw %6, 16($sp)\n\t"
                   "sw %7, 20($sp)\n\t"
                   "syscall\n\t"
                   "addiu $sp, $sp, 32"
                   : "+r"(v0), "+r"(a3)
                   : "r"(a0), "r"(a1), "r"(a2), "r"(a3), "r"(e), "r"(f)
                   : "memory", "$1", "$3", "$8", "$9", "$10", "$11", "$12",
                     "$13", "$14", "$15", "$24", "$25", "hi", "lo");
  return a3 ? -v0 : v0;
}
#elif defined(__sh__)
/* The SuperH numbers are the i386 numbers. */
enum {
  NR_read = 3, NR_write = 4, NR_open = 5, NR_close = 6, NR_unlink = 10,
  NR_rename = 38, NR_mkdir = 39, NR_rmdir = 40, NR_munmap = 91,
  NR_mprotect = 125, NR_llseek = 140, NR_nanosleep = 162, NR_mmap2 = 192,
  NR_fstat64 = 197, NR_stat64 = 195, NR_exit_group = 252,
  NR_clock_gettime = 265, NR_ftruncate64 = 194, NR_getdents64 = 220,
};

/* Does one system call with up to six arguments (number in r3, arguments
   in r4-r7, r0 and r1, result in r0). */
static inline s32 sys6(s32 nr, s32 a, s32 b, s32 c, s32 d, s32 e, s32 f) {
  register s32 r3 __asm__("r3") = nr;
  register s32 r4 __asm__("r4") = a;
  register s32 r5 __asm__("r5") = b;
  register s32 r6 __asm__("r6") = c;
  register s32 r7 __asm__("r7") = d;
  register s32 r0 __asm__("r0") = e;
  register s32 r1 __asm__("r1") = f;
  __asm__ volatile("trapa #0x16"
                   : "+r"(r0)
                   : "r"(r3), "r"(r4), "r"(r5), "r"(r6), "r"(r7), "r"(r1)
                   : "memory");
  return r0;
}
#else
#error "cerun: unsupported processor"
#endif

/* Does one system call with fewer arguments. */
#define sys0(n) sys6((n), 0, 0, 0, 0, 0, 0)
#define sys1(n, a) sys6((n), (s32)(a), 0, 0, 0, 0, 0)
#define sys2(n, a, b) sys6((n), (s32)(a), (s32)(b), 0, 0, 0, 0)
#define sys3(n, a, b, c) sys6((n), (s32)(a), (s32)(b), (s32)(c), 0, 0, 0)
#define sys4(n, a, b, c, d)                                                    \
  sys6((n), (s32)(a), (s32)(b), (s32)(c), (s32)(d), 0, 0)

/* Linux constants that cerun uses. */
enum {
  L_O_RDONLY = 0, L_O_WRONLY = 1, L_O_RDWR = 2,
#if defined(__mips__)
  L_O_CREAT = 0x100, L_O_TRUNC = 0x200, L_O_EXCL = 0x400,
  L_MAP_ANONYMOUS = 0x800,
#else
  L_O_CREAT = 0x40, L_O_TRUNC = 0x200, L_O_EXCL = 0x80,
  L_MAP_ANONYMOUS = 0x20,
#endif
  L_PROT_READ = 1, L_PROT_WRITE = 2, L_PROT_EXEC = 4,
  L_MAP_PRIVATE = 2, L_MAP_FIXED = 0x10,
  L_MAP_FIXED_NOREPLACE = 0x100000,
  L_CLOCK_REALTIME = 0, L_CLOCK_MONOTONIC = 1,
  L_ENOENT = 2, L_EEXIST = 17,
};

struct l_timespec {
  s32 tv_sec;
  s32 tv_nsec;
};

#endif /* CERUN_SYS_H */
