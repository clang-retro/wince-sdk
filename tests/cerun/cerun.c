/*
 * cerun.c - runs a Windows CE program on Linux, for the tests.
 *
 * cerun loads a Windows CE PE program, gives it the coredll.dll functions in
 * the table at the end of this file, and calls its entry point. It runs
 * under qemu-user (qemu-arm, qemu-i386, qemu-mipsel or qemu-sh4), so the tests need no
 * Windows CE device, emulator image or other file from Microsoft.
 *
 * cerun does not link a C library: the functions here use the calling
 * convention of Windows CE, which is not the one of a C library for Linux on
 * ARM. Build it with build-cerun.sh.
 *
 * Usage: cerun PROGRAM.EXE [ARGUMENTS...]
 *
 * The exit status is the exit code of the program. Paths that the program
 * gives to CreateFileW and the other file functions start at the current
 * directory: "\dir\file.txt" and "dir\file.txt" are "./dir/file.txt".
 *
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */
#include "sys.h"

#include <stdarg.h>

/* Windows CE on SuperH: the caller keeps a 16-byte home area for the first
   four arguments, so the fifth argument is at offset 16 of the stack. The
   GCC ABI of cerun reads the fifth argument at offset 0. HOME_AREA adds four
   unused words after the fourth argument of each function that has more
   than four arguments, so that the other arguments are at the correct
   offsets. The other processors need nothing. */
#if defined(__sh__)
#define HOME_UNUSED __attribute__((unused))
#define HOME_AREA                                                              \
  , u32 home0 HOME_UNUSED, u32 home1 HOME_UNUSED, u32 home2 HOME_UNUSED,       \
      u32 home3 HOME_UNUSED
#define HOME_ARGS , 0, 0, 0, 0
#else
#define HOME_AREA
#define HOME_ARGS
#endif

typedef u16 wchar;

/* ---------------------------------------------------------------------- */
/* Small C library functions.                                              */
/* ---------------------------------------------------------------------- */

/** Copies n bytes from s to d. The compiler can call this function. */
void *memcpy(void *d, const void *s, usize n) {
  u8 *dp = d;
  const u8 *sp = s;
  while (n--)
    *dp++ = *sp++;
  return d;
}

/** Copies n bytes from s to d. The areas can overlap. */
void *memmove(void *d, const void *s, usize n) {
  u8 *dp = d;
  const u8 *sp = s;
  if (dp < sp) {
    while (n--)
      *dp++ = *sp++;
  } else {
    while (n--)
      dp[n] = sp[n];
  }
  return d;
}

/** Sets n bytes at d to c. The compiler can call this function. */
void *memset(void *d, int c, usize n) {
  u8 *dp = d;
  while (n--)
    *dp++ = (u8)c;
  return d;
}

/** Compares n bytes. */
int memcmp(const void *a, const void *b, usize n) {
  const u8 *ap = a, *bp = b;
  for (; n; n--, ap++, bp++)
    if (*ap != *bp)
      return *ap - *bp;
  return 0;
}

/** Returns the length of a string. */
static usize str_len(const char *s) {
  usize n = 0;
  while (s[n])
    n++;
  return n;
}

/** Returns the length of a UTF-16 string. */
static usize wstr_len(const wchar *s) {
  usize n = 0;
  while (s[n])
    n++;
  return n;
}

/** Returns c in lower case, for ASCII letters. */
static int to_lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

/** Compares two ASCII strings and ignores case. */
static int str_ieq(const char *a, const char *b) {
  while (*a && to_lower(*a) == to_lower(*b))
    a++, b++;
  return to_lower(*a) == to_lower(*b);
}

/** Compares an ASCII string with a UTF-16 string and ignores case. */
static int wstr_ieq_ascii(const wchar *a, const char *b) {
  while (*a && *a < 128 && to_lower(*a) == to_lower(*b))
    a++, b++;
  return *a == 0 && *b == 0;
}

/* ---------------------------------------------------------------------- */
/* Output for the messages of cerun.                                       */
/* ---------------------------------------------------------------------- */

/** Writes a buffer to a Linux file descriptor. */
static void out_raw(int fd, const char *s, usize n) {
  while (n) {
    s32 r = sys3(NR_write, fd, s, n);
    if (r <= 0)
      return;
    s += r;
    n -= r;
  }
}

/** Writes a number in a base to a buffer and returns the length. */
static int fmt_num(char *buf, u32 v, int base, int neg) {
  char tmp[12];
  int n = 0, i = 0;
  do {
    tmp[n++] = "0123456789abcdef"[v % base];
    v /= base;
  } while (v);
  if (neg)
    buf[i++] = '-';
  while (n)
    buf[i++] = tmp[--n];
  return i;
}

/** Writes a message to stderr: %s, %d, %u, %x, %c and %S (UTF-16). */
static void msg(const char *fmt, ...) {
  char buf[512];
  usize n = 0;
  va_list ap;
  va_start(ap, fmt);
  for (; *fmt && n < sizeof buf - 16; fmt++) {
    if (*fmt != '%') {
      buf[n++] = *fmt;
      continue;
    }
    switch (*++fmt) {
    case 's': {
      const char *s = va_arg(ap, const char *);
      if (!s)
        s = "(null)";
      while (*s && n < sizeof buf - 16)
        buf[n++] = *s++;
      break;
    }
    case 'S': {
      const wchar *s = va_arg(ap, const wchar *);
      while (s && *s && n < sizeof buf - 16)
        buf[n++] = *s < 128 ? (char)*s : '?', s++;
      break;
    }
    case 'd': {
      s32 v = va_arg(ap, s32);
      n += fmt_num(buf + n, v < 0 ? -(u32)v : (u32)v, 10, v < 0);
      break;
    }
    case 'u':
      n += fmt_num(buf + n, va_arg(ap, u32), 10, 0);
      break;
    case 'x':
      n += fmt_num(buf + n, va_arg(ap, u32), 16, 0);
      break;
    case 'c':
      buf[n++] = (char)va_arg(ap, int);
      break;
    default:
      buf[n++] = *fmt;
      break;
    }
  }
  va_end(ap);
  out_raw(2, buf, n);
}

/** Writes a message to stderr and ends cerun with exit status 125. */
static void __attribute__((noreturn)) fail(const char *what, const char *arg) {
  msg("cerun: %s%s\n", what, arg ? arg : "");
  sys1(NR_exit_group, 125);
  __builtin_unreachable();
}

/* ---------------------------------------------------------------------- */
/* Memory.                                                                 */
/* ---------------------------------------------------------------------- */

/** Maps anonymous memory, at addr when fixed is set. Returns 0 on failure. */
static void *map_mem(u32 addr, usize size, int fixed) {
  s32 flags = L_MAP_PRIVATE | L_MAP_ANONYMOUS;
  if (fixed)
    flags |= L_MAP_FIXED_NOREPLACE;
  s32 r = sys6(NR_mmap2, (s32)addr, (s32)size,
               L_PROT_READ | L_PROT_WRITE | L_PROT_EXEC, flags, -1, 0);
  if ((u32)r >= 0xfffff000u)
    return 0;
  if (fixed && (u32)r != addr) {
    sys2(NR_munmap, r, size);
    return 0;
  }
  return (void *)r;
}

/* A heap block has a header with its size; free blocks are in a list. */
struct block {
  usize size; /* bytes after the header */
  struct block *next;
};

static struct block *free_list;

/** Allocates n bytes of zeroed memory. Returns 0 when there is none. */
static void *heap_alloc(usize n) {
  n = (n + 7) & ~7u;
  if (n == 0)
    n = 8;
  for (struct block **p = &free_list; *p; p = &(*p)->next) {
    if ((*p)->size >= n) {
      struct block *b = *p;
      *p = b->next;
      memset(b + 1, 0, b->size);
      return b + 1;
    }
  }
  usize total = (n + sizeof(struct block) + 0xffff) & ~0xffffu;
  struct block *b = map_mem(0, total, 0);
  if (!b)
    return 0;
  b->size = total - sizeof(struct block);
  return b + 1;
}

/** Gives a block back to the heap. */
static void heap_free(void *p) {
  if (!p)
    return;
  struct block *b = (struct block *)p - 1;
  b->next = free_list;
  free_list = b;
}

/** Returns the usable size of a block. */
static usize heap_size(void *p) { return ((struct block *)p - 1)->size; }

/** Changes the size of a block; the contents stay. */
static void *heap_realloc(void *p, usize n) {
  if (!p)
    return heap_alloc(n);
  if (heap_size(p) >= n)
    return p;
  void *q = heap_alloc(n);
  if (q) {
    memcpy(q, p, heap_size(p));
    heap_free(p);
  }
  return q;
}

/* ---------------------------------------------------------------------- */
/* The loaded program.                                                     */
/* ---------------------------------------------------------------------- */

static u8 *image;        /* where the program is in memory */
static const char *prog; /* the host path of the program */
static u32 last_error;

/** Reads a little-endian 16-bit value. */
static u32 rd16(const u8 *p) { return p[0] | p[1] << 8; }
/** Reads a little-endian 32-bit value. */
static u32 rd32(const u8 *p) {
  return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24;
}
/** Writes a little-endian 32-bit value. */
static void wr32(u8 *p, u32 v) {
  p[0] = v, p[1] = v >> 8, p[2] = v >> 16, p[3] = v >> 24;
}

#if defined(__arm__)
static const u32 machines[] = {0x1c0, 0x1c2, 0};
#elif defined(__i386__)
static const u32 machines[] = {0x14c, 0};
#elif defined(__sh__)
static const u32 machines[] = {0x1a2, 0x1a3, 0x1a6, 0};
#else
static const u32 machines[] = {0x166, 0x266, 0x366, 0x466, 0};
#endif

/** Reads the whole file at path into new memory; *size gets its size. */
static u8 *read_file(const char *path, usize *size) {
  s32 fd = sys2(NR_open, path, L_O_RDONLY);
  if (fd < 0)
    fail("cannot open ", path);
  usize cap = 1 << 20, n = 0;
  u8 *buf = map_mem(0, cap, 0);
  for (;;) {
    if (n == cap) {
      u8 *bigger = map_mem(0, cap * 2, 0);
      if (!bigger)
        fail("out of memory", 0);
      memcpy(bigger, buf, n);
      sys2(NR_munmap, buf, cap);
      buf = bigger, cap *= 2;
    }
    s32 r = sys3(NR_read, fd, buf + n, cap - n);
    if (r < 0)
      fail("cannot read ", path);
    if (r == 0)
      break;
    n += r;
  }
  sys1(NR_close, fd);
  *size = n;
  return buf;
}

/** Applies the base relocations of the program for a load at another
    address: delta is the load address minus the image base. */
static void relocate(const u8 *opt, u32 delta) {
  u32 rva = rd32(opt + 96 + 5 * 8), size = rd32(opt + 96 + 5 * 8 + 4);
  if (!size)
    fail("the program is not at its image base and has no relocations", 0);
  const u8 *p = image + rva, *end = p + size;
  while (p < end) {
    u32 page = rd32(p), bytes = rd32(p + 4);
    if (bytes < 8)
      break;
    for (u32 i = 8; i < bytes; i += 2) {
      u32 e = rd16(p + i), type = e >> 12;
      u8 *at = image + page + (e & 0xfff);
      switch (type) {
      case 0: /* ABSOLUTE: padding */
        break;
      case 3: /* HIGHLOW */
        wr32(at, rd32(at) + delta);
        break;
#if defined(__arm__)
      case 5: { /* ARM_MOV32A: MOVW and MOVT */
        u32 lo = rd32(at), hi = rd32(at + 4);
        u32 v = (((lo >> 4) & 0xf000) | (lo & 0xfff)) |
                ((((hi >> 4) & 0xf000) | (hi & 0xfff)) << 16);
        v += delta;
        wr32(at, (lo & 0xfff0f000) | ((v & 0xf000) << 4) | (v & 0xfff));
        wr32(at + 4, (hi & 0xfff0f000) | ((v >> 12) & 0xf0000) |
                         ((v >> 16) & 0xfff));
        break;
      }
#endif
      default:
        msg("cerun: base relocation type %u not supported\n", type);
        sys1(NR_exit_group, 125);
      }
    }
    p += bytes;
  }
}

struct stub {
  const char *name;
  void *fn;
};
static const struct stub coredll[];

/** Is called in place of a coredll function that cerun does not have. */
static u32 missing_import(void) {
  fail("the program called a coredll function that cerun does not have "
       "(the list is above)",
       0);
}

/** Returns the cerun function for a coredll export name, or 0. */
static void *find_stub(const char *name) {
  for (const struct stub *s = coredll; s->name; s++)
    if (!memcmp(s->name, name, str_len(name) + 1))
      return s->fn;
  return 0;
}

/** Fills in the import address table of the program. */
static void bind_imports(const u8 *opt) {
  u32 rva = rd32(opt + 96 + 1 * 8);
  if (!rva)
    return;
  for (const u8 *d = image + rva; rd32(d + 12); d += 20) {
    const char *dll = (const char *)image + rd32(d + 12);
    if (!str_ieq(dll, "coredll.dll") && !str_ieq(dll, "coredll"))
      fail("the program imports from a DLL that cerun does not have: ", dll);
    u32 lookup = rd32(d) ? rd32(d) : rd32(d + 16);
    u8 *iat = image + rd32(d + 16);
    for (const u8 *t = image + lookup; rd32(t); t += 4, iat += 4) {
      u32 v = rd32(t);
      void *fn = 0;
      if (v & 0x80000000u) {
        msg("cerun: import by ordinal %u is not supported\n", v & 0xffff);
      } else {
        const char *name = (const char *)image + v + 2;
        fn = find_stub(name);
        if (!fn)
          msg("cerun: no coredll function %s in cerun\n", name);
      }
      wr32(iat, (u32)(fn ? fn : (void *)missing_import));
    }
  }
}

/** Loads the program and returns its entry point. */
static void *load(const char *path) {
  usize size;
  const u8 *f = read_file(path, &size);
  if (size < 64 || f[0] != 'M' || f[1] != 'Z')
    fail("not a program: ", path);
  const u8 *pe = f + rd32(f + 60);
  if (memcmp(pe, "PE\0\0", 4))
    fail("not a PE program: ", path);
  u32 machine = rd16(pe + 4), nsec = rd16(pe + 6), optsize = rd16(pe + 20);
  const u8 *opt = pe + 24;
  int ok = 0;
  for (const u32 *m = machines; *m; m++)
    ok |= *m == machine;
  if (!ok)
    fail("the program is for another processor: ", path);
  if (rd16(opt) != 0x10b)
    fail("not a 32-bit PE program: ", path);
  if (rd16(opt + 68) != 9)
    msg("cerun: warning: the subsystem is %u, not 9 (Windows CE)\n",
        rd16(opt + 68));
  u32 base = rd32(opt + 28), imgsize = rd32(opt + 56);
  u32 hdrsize = rd32(opt + 60);
  image = map_mem(base, imgsize, 1);
  if (!image)
    image = map_mem(0, imgsize, 0);
  if (!image)
    fail("cannot get memory for the program", 0);
  memcpy(image, f, hdrsize < size ? hdrsize : size);
  const u8 *sec = opt + optsize;
  for (u32 i = 0; i < nsec; i++, sec += 40) {
    u32 vsize = rd32(sec + 8), va = rd32(sec + 12);
    u32 rawsize = rd32(sec + 16), raw = rd32(sec + 20);
    if (rawsize > vsize && vsize)
      rawsize = vsize;
    if (raw + rawsize > size)
      fail("a section is past the end of the file", 0);
    memcpy(image + va, f + raw, rawsize);
  }
  if ((u32)image != base)
    relocate(opt, (u32)image - base);
  bind_imports(opt);
  return image + rd32(opt + 16);
}

/* ---------------------------------------------------------------------- */
/* Handles and paths.                                                      */
/* ---------------------------------------------------------------------- */

#define INVALID_HANDLE ((void *)-1)
#define MAX_HANDLES 64
#define HANDLE_BASE 0x1000

static s32 handles[MAX_HANDLES]; /* Linux descriptor + 1, or 0 when free */

/** Makes a handle for a Linux descriptor. */
static void *new_handle(s32 fd) {
  for (int i = 0; i < MAX_HANDLES; i++)
    if (!handles[i]) {
      handles[i] = fd + 1;
      return (void *)(HANDLE_BASE + i * 4);
    }
  sys1(NR_close, fd);
  return INVALID_HANDLE;
}

/** Returns the Linux descriptor of a handle, or -1. */
static s32 handle_fd(void *h) {
  u32 i = ((u32)h - HANDLE_BASE) / 4;
  if ((u32)h < HANDLE_BASE || i >= MAX_HANDLES || !handles[i])
    return -1;
  return handles[i] - 1;
}

/** Converts UTF-16 to UTF-8; returns the length without the 0. */
static usize to_utf8(const wchar *w, usize wn, char *out, usize cap) {
  usize n = 0;
  for (usize i = 0; i < wn; i++) {
    u32 c = w[i];
    if (c >= 0xd800 && c < 0xdc00 && i + 1 < wn && w[i + 1] >= 0xdc00 &&
        w[i + 1] < 0xe000)
      c = 0x10000 + ((c - 0xd800) << 10) + (w[++i] - 0xdc00);
    u8 b[4];
    int k;
    if (c < 0x80)
      b[0] = c, k = 1;
    else if (c < 0x800)
      b[0] = 0xc0 | c >> 6, b[1] = 0x80 | (c & 63), k = 2;
    else if (c < 0x10000)
      b[0] = 0xe0 | c >> 12, b[1] = 0x80 | (c >> 6 & 63),
      b[2] = 0x80 | (c & 63), k = 3;
    else
      b[0] = 0xf0 | c >> 18, b[1] = 0x80 | (c >> 12 & 63),
      b[2] = 0x80 | (c >> 6 & 63), b[3] = 0x80 | (c & 63), k = 4;
    for (int j = 0; j < k; j++) {
      if (out && n < cap)
        out[n] = b[j];
      n++;
    }
  }
  return n;
}

/** Converts UTF-8 to UTF-16; returns the length in units without the 0. */
static usize from_utf8(const char *s, usize sn, wchar *out, usize cap) {
  usize n = 0;
  for (usize i = 0; i < sn;) {
    u32 c = (u8)s[i++];
    int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
    if (more)
      c &= 0x3f >> more;
    while (more-- && i < sn)
      c = c << 6 | ((u8)s[i++] & 63);
    if (c >= 0x10000) {
      if (out && n + 1 < cap)
        out[n] = 0xd800 + ((c - 0x10000) >> 10),
        out[n + 1] = 0xdc00 + ((c - 0x10000) & 0x3ff);
      n += 2;
    } else {
      if (out && n < cap)
        out[n] = c;
      n++;
    }
  }
  return n;
}

/** Converts a Windows CE path to a host path under the current directory.
    The special names of the standard streams stay as they are. */
static void host_path(const wchar *w, char *out, usize cap) {
  usize n = 0;
  out[n++] = '.';
  out[n++] = '/';
  while (*w == '\\' || *w == '/')
    w++;
  n += to_utf8(w, wstr_len(w), out + n, cap - n - 1);
  if (n >= cap)
    n = cap - 1;
  out[n] = 0;
  for (usize i = 0; i < n; i++)
    if (out[i] == '\\')
      out[i] = '/';
}

/** Gives last_error the Windows code for a Linux error number. */
static void set_error_from(s32 err) {
  switch (-err) {
  case L_ENOENT:
    last_error = 2; /* ERROR_FILE_NOT_FOUND */
    break;
  case L_EEXIST:
    last_error = 80; /* ERROR_FILE_EXISTS */
    break;
  default:
    last_error = 5; /* ERROR_ACCESS_DENIED */
    break;
  }
}

/* ---------------------------------------------------------------------- */
/* The coredll.dll functions.                                              */
/* ---------------------------------------------------------------------- */

static u32 GetLastError(void) { return last_error; }
static void SetLastError(u32 e) { last_error = e; }

/** Returns milliseconds since an arbitrary time. */
static u32 GetTickCount(void) {
  struct l_timespec ts;
  sys2(NR_clock_gettime, L_CLOCK_MONOTONIC, &ts);
  return (u32)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/** Waits ms milliseconds. */
static void Sleep(u32 ms) {
  struct l_timespec ts = {(s32)(ms / 1000), (s32)(ms % 1000) * 1000000};
  sys2(NR_nanosleep, &ts, 0);
}

/** Fills a SYSTEMTIME with the time in UTC. */
static void GetSystemTime(u16 *st) {
  struct l_timespec ts;
  sys2(NR_clock_gettime, L_CLOCK_REALTIME, &ts);
  u32 secs = ts.tv_sec, days = secs / 86400, rem = secs % 86400;
  /* Civil date from days since 1970-01-01 (Howard Hinnant's algorithm). */
  s32 z = days + 719468, era = z / 146097;
  u32 doe = z - era * 146097;
  u32 yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  u32 doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  u32 mp = (5 * doy + 2) / 153, d = doy - (153 * mp + 2) / 5 + 1;
  u32 m = mp < 10 ? mp + 3 : mp - 9, y = yoe + era * 400 + (m <= 2);
  st[0] = y, st[1] = m, st[2] = (days + 4) % 7, st[3] = d;
  st[4] = rem / 3600, st[5] = rem / 60 % 60, st[6] = rem % 60;
  st[7] = ts.tv_nsec / 1000000;
}

/** Returns a performance counter in microseconds. */
static int QueryPerformanceCounter(u64 *c) {
  struct l_timespec ts;
  sys2(NR_clock_gettime, L_CLOCK_MONOTONIC, &ts);
  *c = (u64)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
  return 1;
}

/** Returns the frequency of QueryPerformanceCounter. */
static int QueryPerformanceFrequency(u64 *f) {
  *f = 1000000;
  return 1;
}

#define PROCESS_HEAP ((void *)0x5000)

static void *GetProcessHeap(void) { return PROCESS_HEAP; }

/** Allocates heap memory; HEAP_ZERO_MEMORY makes no difference here. */
static void *HeapAlloc(void *heap, u32 flags, usize n) {
  (void)heap, (void)flags;
  void *p = heap_alloc(n);
  if (!p)
    last_error = 8; /* ERROR_NOT_ENOUGH_MEMORY */
  return p;
}

/** Frees a block of the heap. */
static int HeapFree(void *heap, u32 flags, void *p) {
  (void)heap, (void)flags;
  heap_free(p);
  return 1;
}

/** Changes the size of a block of the heap. */
static void *HeapReAlloc(void *heap, u32 flags, void *p, usize n) {
  (void)heap, (void)flags;
  return heap_realloc(p, n);
}

/** Returns the size of a block of the heap. */
static usize HeapSize(void *heap, u32 flags, void *p) {
  (void)heap, (void)flags;
  return heap_size(p);
}

/** Allocates a block of the heap (LMEM_ZEROINIT is always applied). */
static void *LocalAlloc(u32 flags, usize n) {
  (void)flags;
  return heap_alloc(n);
}

/** Frees a block of the heap. Returns 0. */
static void *LocalFree(void *p) {
  heap_free(p);
  return 0;
}

/** Changes the size of a block of the heap. */
static void *LocalReAlloc(void *p, usize n, u32 flags) {
  (void)flags;
  return heap_realloc(p, n);
}

/** Reserves and commits memory in one step; page protection is ignored. */
static void *VirtualAlloc(void *addr, usize n, u32 type, u32 prot) {
  (void)type, (void)prot;
  if (addr)
    return addr; /* commit of reserved memory: it is already there */
  return map_mem(0, (n + 0xfff) & ~0xfffu, 0);
}

/** Releases memory from VirtualAlloc. */
static int VirtualFree(void *addr, usize n, u32 type) {
  (void)addr, (void)n, (void)type;
  return 1;
}

/** Changes no protection: all of the program's memory is writable. */
static int VirtualProtect(void *addr, usize n, u32 prot, u32 *old) {
  (void)addr, (void)n, (void)prot;
  if (old)
    *old = 0x40; /* PAGE_EXECUTE_READWRITE */
  return 1;
}

static const char *stdio_names[3] = {"$cerun_stdin:", "$cerun_stdout:",
                                     "$cerun_stderr:"};

/** Returns the name of a device for a standard stream, as Windows CE does
    when a console driver is loaded. CreateFileW opens these names. */
static int GetStdioPathW(u32 id, wchar *buf, u32 *len) {
  if (id > 2 || !len)
    return 0;
  usize n = str_len(stdio_names[id]);
  if (*len < n + 1) {
    *len = n + 1;
    last_error = 122; /* ERROR_INSUFFICIENT_BUFFER */
    return 0;
  }
  for (usize i = 0; i <= n; i++)
    buf[i] = stdio_names[id][i];
  *len = n + 1;
  return 1;
}

/** Sets the device name of a standard stream. */
static int SetStdioPathW(u32 id, const wchar *path) {
  (void)id, (void)path;
  return 1;
}

/** Opens a file or one of the standard streams. */
static void *CreateFileW(const wchar *name, u32 access, u32 share, void *sa HOME_AREA,
                         u32 disp, u32 attrs, void *tmpl) {
  (void)share, (void)sa, (void)attrs, (void)tmpl;
  for (int i = 0; i < 3; i++)
    if (wstr_ieq_ascii(name, stdio_names[i]))
      return new_handle(i);
  char path[1024];
  host_path(name, path, sizeof path);
  s32 flags = (access & 0x40000000u) ? ((access & 0x80000000u) ? L_O_RDWR
                                                               : L_O_WRONLY)
                                     : L_O_RDONLY;
  switch (disp) {
  case 1: /* CREATE_NEW */
    flags |= L_O_CREAT | L_O_EXCL;
    break;
  case 2: /* CREATE_ALWAYS */
    flags |= L_O_CREAT | L_O_TRUNC;
    break;
  case 4: /* OPEN_ALWAYS */
    flags |= L_O_CREAT;
    break;
  case 5: /* TRUNCATE_EXISTING */
    flags |= L_O_TRUNC;
    break;
  }
  s32 fd = sys3(NR_open, path, flags, 0644);
  if (fd < 0) {
    set_error_from(fd);
    return INVALID_HANDLE;
  }
  last_error = 0;
  return new_handle(fd);
}

/** Closes a handle and its Linux descriptor. */
static int CloseHandle(void *h) {
  u32 i = ((u32)h - HANDLE_BASE) / 4;
  s32 fd = handle_fd(h);
  if (fd < 0) {
    last_error = 6; /* ERROR_INVALID_HANDLE */
    return 0;
  }
  if (fd > 2)
    sys1(NR_close, fd);
  handles[i] = 0;
  return 1;
}

/** Reads from a handle. */
static int ReadFile(void *h, void *buf, u32 n, u32 *done HOME_AREA, void *ov) {
  (void)ov;
  s32 r = sys3(NR_read, handle_fd(h), buf, n);
  if (r < 0) {
    set_error_from(r);
    return 0;
  }
  if (done)
    *done = r;
  return 1;
}

/** Writes all of a buffer to a handle. */
static int WriteFile(void *h, const void *buf, u32 n, u32 *done HOME_AREA, void *ov) {
  (void)ov;
  s32 fd = handle_fd(h), total = 0;
  while ((u32)total < n) {
    s32 r = sys3(NR_write, fd, (const u8 *)buf + total, n - total);
    if (r <= 0) {
      set_error_from(r);
      return 0;
    }
    total += r;
  }
  if (done)
    *done = total;
  return 1;
}

/** Moves the file position; hi is the high half of the distance. */
static u32 SetFilePointer(void *h, s32 lo, s32 *hi, u32 method) {
  s64 dist = hi ? ((s64)*hi << 32) | (u32)lo : lo;
  u64 result;
  s32 r = sys6(NR_llseek, handle_fd(h), (s32)(dist >> 32), (s32)dist,
               (s32)&result, method, 0);
  if (r < 0) {
    set_error_from(r);
    return 0xffffffffu;
  }
  if (hi)
    *hi = (s32)(result >> 32);
  last_error = 0;
  return (u32)result;
}

/** Returns the size of a file, without a change to its position. */
static u32 GetFileSize(void *h, u32 *hi) {
  s32 zero = 0;
  u32 cur = SetFilePointer(h, 0, &zero, 1);
  s32 hi_end = 0;
  u32 end = SetFilePointer(h, 0, &hi_end, 2);
  SetFilePointer(h, cur, &zero, 0);
  if (hi)
    *hi = hi_end;
  return end;
}

static int FlushFileBuffers(void *h) { return handle_fd(h) >= 0; }

/** Deletes a file. */
static int DeleteFileW(const wchar *name) {
  char path[1024];
  host_path(name, path, sizeof path);
  s32 r = sys1(NR_unlink, path);
  if (r < 0) {
    set_error_from(r);
    return 0;
  }
  return 1;
}

/** Renames a file or directory. */
static int MoveFileW(const wchar *from, const wchar *to) {
  char a[1024], b[1024];
  host_path(from, a, sizeof a);
  host_path(to, b, sizeof b);
  s32 r = sys2(NR_rename, a, b);
  if (r < 0) {
    set_error_from(r);
    return 0;
  }
  return 1;
}

/** Makes a directory. */
static int CreateDirectoryW(const wchar *name, void *sa) {
  (void)sa;
  char path[1024];
  host_path(name, path, sizeof path);
  s32 r = sys2(NR_mkdir, path, 0755);
  if (r < 0) {
    set_error_from(r);
    return 0;
  }
  return 1;
}

/** Removes an empty directory. */
static int RemoveDirectoryW(const wchar *name) {
  char path[1024];
  host_path(name, path, sizeof path);
  s32 r = sys1(NR_rmdir, path);
  if (r < 0) {
    set_error_from(r);
    return 0;
  }
  return 1;
}

/** Returns FILE_ATTRIBUTE_DIRECTORY or FILE_ATTRIBUTE_NORMAL. */
static u32 GetFileAttributesW(const wchar *name) {
  char path[1024];
  u32 st[32]; /* struct stat64 is 96 to 104 bytes */
  host_path(name, path, sizeof path);
  s32 r = sys2(NR_stat64, path, st);
  if (r < 0) {
    set_error_from(r);
    return 0xffffffffu;
  }
#if defined(__mips__)
  u32 mode = st[6];
#else
  u32 mode = st[4];
#endif
  return (mode & 0170000) == 0040000 ? 0x10 : 0x80;
}

/** Converts a string to UTF-16. Code page 0 (ANSI) is UTF-8 here too. */
static int MultiByteToWideChar(u32 cp, u32 flags, const char *s, s32 n HOME_AREA,
                               wchar *out, s32 cap) {
  (void)cp, (void)flags;
  usize len = n < 0 ? str_len(s) + 1 : (usize)n;
  usize need = from_utf8(s, len, 0, 0);
  if (cap == 0)
    return need;
  if (need > (usize)cap) {
    last_error = 122;
    return 0;
  }
  from_utf8(s, len, out, cap);
  return need;
}

/** Converts UTF-16 to a string. Code page 0 (ANSI) is UTF-8 here too. */
static int WideCharToMultiByte(u32 cp, u32 flags, const wchar *w, s32 n HOME_AREA,
                               char *out, s32 cap, const char *def,
                               int *used) {
  (void)cp, (void)flags, (void)def;
  if (used)
    *used = 0;
  usize len = n < 0 ? wstr_len(w) + 1 : (usize)n;
  usize need = to_utf8(w, len, 0, 0);
  if (cap == 0)
    return need;
  if (need > (usize)cap) {
    last_error = 122;
    return 0;
  }
  to_utf8(w, len, out, cap);
  return need;
}

static void *tls_slots[64];
static u64 tls_used = 0xf; /* Windows CE keeps the first slots for itself */

/** Allocates a TLS slot. Slots 0 to 3 are reserved, as on Windows CE. */
static u32 TlsAlloc(void) {
  for (u32 i = 0; i < 64; i++)
    if (!(tls_used & (1ull << i))) {
      tls_used |= 1ull << i;
      return i;
    }
  return 0xffffffffu;
}

/** Frees a TLS slot. */
static int TlsFree(u32 i) {
  if (i >= 64)
    return 0;
  tls_used &= ~(1ull << i);
  tls_slots[i] = 0;
  return 1;
}

/** Returns the value of a TLS slot. */
static void *TlsGetValue(u32 i) {
  last_error = 0;
  return i < 64 ? tls_slots[i] : 0;
}

/** Sets the value of a TLS slot. */
static int TlsSetValue(u32 i, void *v) {
  if (i >= 64)
    return 0;
  tls_slots[i] = v;
  return 1;
}

/* cerun runs one thread, so the critical sections do nothing. */

/** Initializes a critical section: does nothing. */
static void InitializeCriticalSection(void *cs) { (void)cs; }
/** Deletes a critical section: does nothing. */
static void DeleteCriticalSection(void *cs) { (void)cs; }
/** Enters a critical section: does nothing. */
static void EnterCriticalSection(void *cs) { (void)cs; }
/** Leaves a critical section: does nothing. */
static void LeaveCriticalSection(void *cs) { (void)cs; }
/** Enters a critical section. cerun has one thread, so it always succeeds. */
static int TryEnterCriticalSection(void *cs) {
  (void)cs;
  return 1;
}

/** Ends the process with an exit code. */
static int TerminateProcess(void *process, u32 code) {
  (void)process;
  sys1(NR_exit_group, code);
  return 0;
}

/** Ends the thread; cerun has only the main thread, so it ends cerun. */
static void ExitThread(u32 code) { sys1(NR_exit_group, code); }

/** Fails: cerun runs one thread. */
static void *CreateThread(void *sa, usize stack, void *fn, void *arg HOME_AREA,
                          u32 flags, u32 *id) {
  (void)sa, (void)stack, (void)fn, (void)arg, (void)flags, (void)id;
  last_error = 50; /* ERROR_NOT_SUPPORTED */
  return 0;
}

/** Returns WAIT_OBJECT_0: cerun has nothing to wait for. */
static u32 WaitForSingleObject(void *h, u32 ms) {
  (void)h, (void)ms;
  return 0;
}

/** Writes debug output to stderr. */
static void OutputDebugStringW(const wchar *s) {
  char buf[1024];
  usize n = to_utf8(s, wstr_len(s), buf, sizeof buf);
  out_raw(2, buf, n < sizeof buf ? n : sizeof buf);
}

/** Writes the message to stdout instead of showing it, and returns IDOK. */
static int MessageBoxW(void *wnd, const wchar *text, const wchar *caption,
                       u32 type) {
  (void)wnd, (void)type;
  char buf[2048];
  usize n = 0;
  buf[n++] = '[';
  if (caption)
    n += to_utf8(caption, wstr_len(caption), buf + n, 500);
  buf[n++] = ']';
  buf[n++] = ' ';
  n += to_utf8(text, wstr_len(text), buf + n, sizeof buf - n - 1);
  if (n > sizeof buf - 1)
    n = sizeof buf - 1;
  buf[n++] = '\n';
  out_raw(1, buf, n);
  return 1; /* IDOK */
}

/** Fills OSVERSIONINFOW: Windows CE 5.0, platform VER_PLATFORM_WIN32_CE. */
static int GetVersionExW(u32 *info) {
  info[1] = 5, info[2] = 0, info[3] = 1400, info[4] = 3;
  memset(info + 5, 0, 128 * 2);
  return 1;
}

/** Returns the Windows CE path of the program, "\<name>". */
static u32 GetModuleFileNameW(void *module, wchar *buf, u32 n) {
  (void)module;
  const char *base = prog;
  for (const char *p = prog; *p; p++)
    if (*p == '/')
      base = p + 1;
  if (n < 2)
    return 0;
  buf[0] = '\\';
  usize len = from_utf8(base, str_len(base), buf + 1, n - 2);
  if (len > n - 2)
    len = n - 2;
  buf[len + 1] = 0;
  return len + 1;
}

#define COREDLL_HANDLE ((void *)0x6000)

/** Returns the program for a null name, and a handle for coredll.dll. */
static void *GetModuleHandleW(const wchar *name) {
  if (!name)
    return image;
  if (wstr_ieq_ascii(name, "coredll.dll") || wstr_ieq_ascii(name, "coredll"))
    return COREDLL_HANDLE;
  last_error = 126; /* ERROR_MOD_NOT_FOUND */
  return 0;
}

static void *LoadLibraryW(const wchar *name) { return GetModuleHandleW(name); }

/** Does nothing: cerun loads no DLLs. */
static int FreeLibrary(void *h) {
  (void)h;
  return 1;
}

/** Finds a coredll function by name. */
static void *GetProcAddressW(void *module, const wchar *name) {
  char buf[128];
  if (module != COREDLL_HANDLE || (u32)name < 0x10000)
    return 0;
  usize n = to_utf8(name, wstr_len(name), buf, sizeof buf - 1);
  buf[n < sizeof buf ? n : sizeof buf - 1] = 0;
  return find_stub(buf);
}

/* ---------------------------------------------------------------------- */
/* More file functions, time conversion and interlocked operations.        */
/* ---------------------------------------------------------------------- */

/** Converts a civil date to days since 1970-01-01 (Howard Hinnant's
    algorithm). */
static s32 days_from_civil(s32 y, u32 m, u32 d) {
  y -= m <= 2;
  s32 era = (y >= 0 ? y : y - 399) / 400;
  u32 yoe = (u32)(y - era * 400);
  u32 doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
  u32 doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (s32)doe - 719468;
}

/** 100 ns units from 1601-01-01 to 1970-01-01. */
#define EPOCH_1601 116444736000000000ULL

/** Converts a SYSTEMTIME to a FILETIME (100 ns units since 1601). */
static int SystemTimeToFileTime(const u16 *st, u32 *ft) {
  s32 days = days_from_civil(st[0], st[1], st[3]);
  u64 secs = (u64)((s64)days * 86400 + st[4] * 3600 + st[5] * 60 + st[6]);
  u64 t = secs * 10000000ULL + st[7] * 10000ULL + EPOCH_1601;
  ft[0] = (u32)t, ft[1] = (u32)(t >> 32);
  return 1;
}

/** Writes the file information of a handle (BY_HANDLE_FILE_INFORMATION) from
    fstat64: the attributes, the times and the size. */
static int GetFileInformationByHandle(void *h, u32 *info) {
  s32 fd = handle_fd(h);
  u32 st[32];
  if (fd < 0) {
    last_error = 6; /* ERROR_INVALID_HANDLE */
    return 0;
  }
  s32 r = sys2(NR_fstat64, fd, st);
  if (r < 0) {
    set_error_from(r);
    return 0;
  }
  /* The offsets (in words) of st_mode, st_size and st_mtime in the struct
     stat64 of each architecture. */
#if defined(__mips__)
  u32 mode = st[6], size_lo = st[14], size_hi = st[15], mtime = st[18];
#elif defined(__i386__) || defined(__sh__)
  u32 mode = st[4], size_lo = st[11], size_hi = st[12], mtime = st[18];
#else
  u32 mode = st[4], size_lo = st[12], size_hi = st[13], mtime = st[20];
#endif
  /* Mode bit S_IFCHR: a device, which has no file information on Windows CE. */
  if ((mode & 0170000) == 0020000) {
    last_error = 1; /* ERROR_INVALID_FUNCTION */
    return 0;
  }
  memset(info, 0, 52);
  info[0] = (mode & 0170000) == 0040000 ? 0x10 : 0x80;
  u64 t = (u64)mtime * 10000000ULL + EPOCH_1601;
  for (int i = 0; i < 3; i++)
    info[1 + 2 * i] = (u32)t, info[2 + 2 * i] = (u32)(t >> 32);
  info[8] = size_hi, info[9] = size_lo, info[10] = 1;
  return 1;
}

/** Cuts or extends a file at the current position (ftruncate64). */
static int SetEndOfFile(void *h) {
  s32 fd = handle_fd(h), zero = 0;
  if (fd < 0) {
    last_error = 6; /* ERROR_INVALID_HANDLE */
    return 0;
  }
  u32 pos = SetFilePointer(h, 0, &zero, 1);
#if defined(__i386__) || defined(__sh__)
  s32 r = sys6(NR_ftruncate64, fd, (s32)pos, zero, 0, 0, 0);
#else
  /* ARM EABI and MIPS o32 put 64-bit arguments in an even register pair. */
  s32 r = sys6(NR_ftruncate64, fd, 0, (s32)pos, zero, 0, 0);
#endif
  if (r < 0) {
    set_error_from(r);
    return 0;
  }
  return 1;
}

/* cerun runs one thread, so the interlocked operations need no lock. */

/** Sets *p to x if it is c. Returns the old value. */
static s32 InterlockedCompareExchange(volatile s32 *p, s32 x, s32 c) {
  s32 old = *p;
  if (old == c)
    *p = x;
  return old;
}

/** Adds 1 to *p. Returns the new value. */
static s32 InterlockedIncrement(volatile s32 *p) { return ++*p; }

/** Subtracts 1 from *p. Returns the new value. */
static s32 InterlockedDecrement(volatile s32 *p) { return --*p; }

/** Sets *p to x. Returns the old value. */
static s32 InterlockedExchange(volatile s32 *p, s32 x) {
  s32 old = *p;
  *p = x;
  return old;
}

/** Adds x to *p. Returns the old value. */
static s32 InterlockedExchangeAdd(volatile s32 *p, s32 x) {
  s32 old = *p;
  *p += x;
  return old;
}

/* ---------------------------------------------------------------------- */
/* Directory search, file attributes, disk space and processes.            */
/* ---------------------------------------------------------------------- */

/* The searches of FindFirstFileW: the directory descriptor, the pattern
   (UTF-8) and the host directory, for each handle. */
#define MAX_FINDS 8
#define FIND_BASE 0x3000
static struct {
  s32 fd;      /* the Linux descriptor + 1, or 0 when free */
  char pattern[128];
  char dir[512];
  u8 buf[1024]; /* getdents64 records */
  s32 len, pos;
} finds[MAX_FINDS];

/** Tests a name against a pattern with * and ?, without regard to case. */
static int wild_match(const char *pat, const char *name) {
  if (!*pat)
    return !*name;
  if (*pat == '*')
    return wild_match(pat + 1, name) || (*name && wild_match(pat, name + 1));
  if (!*name)
    return 0;
  if (*pat != '?' && to_lower(*pat) != to_lower(*name))
    return 0;
  return wild_match(pat + 1, name + 1);
}

/** Fills WIN32_FIND_DATAW (Windows CE form) for a host file. Returns 0 if
    the file does not exist. */
static int fill_find_data(const char *dir, const char *name, u32 *data) {
  char path[1024];
  usize n = str_len(dir), k = str_len(name);
  if (n + k + 2 > sizeof path)
    return 0;
  memcpy(path, dir, n);
  path[n] = '/';
  memcpy(path + n + 1, name, k + 1);
  u32 st[32];
  if (sys2(NR_stat64, path, st) < 0)
    return 0;
#if defined(__mips__)
  u32 mode = st[6], size_lo = st[14], size_hi = st[15], mtime = st[18];
#elif defined(__i386__) || defined(__sh__)
  u32 mode = st[4], size_lo = st[11], size_hi = st[12], mtime = st[18];
#else
  u32 mode = st[4], size_lo = st[12], size_hi = st[13], mtime = st[20];
#endif
  memset(data, 0, 10 * 4 + 260 * 2);
  data[0] = (mode & 0170000) == 0040000 ? 0x10 : 0x80;
  u64 t = (u64)mtime * 10000000ULL + EPOCH_1601;
  for (int i = 0; i < 3; i++)
    data[1 + 2 * i] = (u32)t, data[2 + 2 * i] = (u32)(t >> 32);
  data[7] = size_hi, data[8] = size_lo;
  wchar *out = (wchar *)(data + 10);
  usize len = from_utf8(name, k, out, 259);
  out[len < 259 ? len : 259] = 0;
  return 1;
}

/** Returns the search of a find handle, or -1. */
static int find_index(void *h) {
  u32 i = ((u32)h - FIND_BASE) / 4;
  if ((u32)h < FIND_BASE || i >= MAX_FINDS || !finds[i].fd)
    return -1;
  return (int)i;
}

/** Finds the next entry of a search that matches its pattern. */
static int FindNextFileW(void *h, u32 *data) {
  int i = find_index(h);
  if (i < 0) {
    last_error = 6; /* ERROR_INVALID_HANDLE */
    return 0;
  }
  for (;;) {
    if (finds[i].pos >= finds[i].len) {
      s32 r = sys3(NR_getdents64, finds[i].fd - 1, finds[i].buf,
                   sizeof finds[i].buf);
      if (r <= 0) {
        last_error = 18; /* ERROR_NO_MORE_FILES */
        return 0;
      }
      finds[i].len = r, finds[i].pos = 0;
    }
    /* struct linux_dirent64: ino (8), off (8), reclen (2), type (1), name */
    u8 *e = finds[i].buf + finds[i].pos;
    finds[i].pos += rd16(e + 16);
    const char *name = (const char *)e + 19;
    if (!memcmp(name, ".", 2) || !memcmp(name, "..", 3))
      continue;
    if (wild_match(finds[i].pattern, name) &&
        fill_find_data(finds[i].dir, name, data))
      return 1;
  }
}

/** Starts a search for the files that match a pattern (* and ? in the last
    part of the name). */
static void *FindFirstFileW(const wchar *pattern, u32 *data) {
  char path[1024];
  host_path(pattern, path, sizeof path);
  char *slash = 0;
  for (char *p = path; *p; p++)
    if (*p == '/')
      slash = p;
  int i = 0;
  while (i < MAX_FINDS && finds[i].fd)
    i++;
  if (i == MAX_FINDS || !slash || str_len(slash + 1) >= sizeof finds[i].pattern ||
      (usize)(slash - path) >= sizeof finds[i].dir) {
    last_error = 4; /* ERROR_TOO_MANY_OPEN_FILES */
    return INVALID_HANDLE;
  }
  *slash = 0;
  memcpy(finds[i].pattern, slash + 1, str_len(slash + 1) + 1);
  memcpy(finds[i].dir, path, str_len(path) + 1);
  s32 fd = sys2(NR_open, path, L_O_RDONLY);
  if (fd < 0) {
    last_error = 3; /* ERROR_PATH_NOT_FOUND */
    return INVALID_HANDLE;
  }
  finds[i].fd = fd + 1, finds[i].len = finds[i].pos = 0;
  void *h = (void *)(FIND_BASE + i * 4);
  if (!FindNextFileW(h, data)) {
    sys1(NR_close, fd);
    finds[i].fd = 0;
    last_error = 2; /* ERROR_FILE_NOT_FOUND */
    return INVALID_HANDLE;
  }
  return h;
}

/** Ends a search. */
static int FindClose(void *h) {
  int i = find_index(h);
  if (i < 0) {
    last_error = 6; /* ERROR_INVALID_HANDLE */
    return 0;
  }
  sys1(NR_close, finds[i].fd - 1);
  finds[i].fd = 0;
  return 1;
}

/** Sets the attributes of a file: cerun keeps none, so it only checks that
    the file exists. */
static int SetFileAttributesW(const wchar *name, u32 attributes) {
  (void)attributes;
  return GetFileAttributesW(name) != 0xffffffffu;
}

/** Gives the free space of a disk: cerun says 1 GB of 2 GB is free. */
static int GetDiskFreeSpaceExW(const wchar *root, u64 *avail, u64 *total,
                               u64 *free_bytes) {
  (void)root;
  if (avail)
    *avail = 1ULL << 30;
  if (total)
    *total = 2ULL << 30;
  if (free_bytes)
    *free_bytes = 1ULL << 30;
  return 1;
}

/** Fails: cerun runs one program. */
static int CreateProcessW(const wchar *app, wchar *cmd, void *psa, void *tsa HOME_AREA,
                          int inherit, u32 flags, void *env, const wchar *dir,
                          void *si, void *pi) {
  (void)app, (void)cmd, (void)psa, (void)tsa, (void)inherit, (void)flags;
  (void)env, (void)dir, (void)si, (void)pi;
  last_error = 50; /* ERROR_NOT_SUPPORTED */
  return 0;
}

#define F(name) {#name, (void *)name}
static const struct stub coredll[] = {
    F(CloseHandle),
    F(CreateDirectoryW),
    F(CreateFileW),
    F(CreateProcessW),
    F(CreateThread),
    F(DeleteCriticalSection),
    F(DeleteFileW),
    F(EnterCriticalSection),
    F(ExitThread),
    F(FindClose),
    F(FindFirstFileW),
    F(FindNextFileW),
    F(FlushFileBuffers),
    F(FreeLibrary),
    F(GetDiskFreeSpaceExW),
    F(GetFileAttributesW),
    F(GetFileInformationByHandle),
    F(GetFileSize),
    F(GetLastError),
    F(GetModuleFileNameW),
    F(GetModuleHandleW),
    F(GetProcAddressW),
    F(GetProcessHeap),
    F(GetStdioPathW),
    F(GetSystemTime),
    F(GetTickCount),
    F(GetVersionExW),
    F(HeapAlloc),
    F(HeapFree),
    F(HeapReAlloc),
    F(HeapSize),
    F(InitializeCriticalSection),
    F(InterlockedCompareExchange),
    F(InterlockedDecrement),
    F(InterlockedExchange),
    F(InterlockedExchangeAdd),
    F(InterlockedIncrement),
    F(LeaveCriticalSection),
    F(LoadLibraryW),
    F(LocalAlloc),
    F(LocalFree),
    F(LocalReAlloc),
    F(MessageBoxW),
    F(MoveFileW),
    F(MultiByteToWideChar),
    F(OutputDebugStringW),
    F(QueryPerformanceCounter),
    F(QueryPerformanceFrequency),
    F(ReadFile),
    F(RemoveDirectoryW),
    F(SetEndOfFile),
    F(SetFileAttributesW),
    F(SetFilePointer),
    F(SetLastError),
    F(SetStdioPathW),
    F(Sleep),
    F(SystemTimeToFileTime),
    F(TerminateProcess),
    F(TlsAlloc),
    F(TlsFree),
    F(TlsGetValue),
    F(TlsSetValue),
    F(TryEnterCriticalSection),
    F(VirtualAlloc),
    F(VirtualFree),
    F(VirtualProtect),
    F(WaitForSingleObject),
    F(WideCharToMultiByte),
    F(WriteFile),
    {0, 0},
};
#undef F

/* ---------------------------------------------------------------------- */
/* Start.                                                                  */
/* ---------------------------------------------------------------------- */

/* The entry point of a Windows CE program gets the arguments of WinMain. */
typedef int (*entry_fn)(void *instance, void *prev, wchar *cmdline,
                        int show HOME_AREA);

/** Loads the program in argv[1] and runs it with the other arguments. */
int cerun_main(int argc, char **argv) {
  if (argc < 2)
    fail("usage: cerun PROGRAM.EXE [ARGUMENTS...]", 0);
  prog = argv[1];
  entry_fn entry = (entry_fn)load(prog);

  /* The command line: the arguments without the program name, in quotes
     when they have spaces, as Windows CE gives it to WinMain. */
  usize cap = 1;
  for (int i = 2; i < argc; i++)
    cap += str_len(argv[i]) * 2 + 3;
  wchar *cmd = heap_alloc(cap * 2);
  usize n = 0;
  for (int i = 2; i < argc; i++) {
    int quote = 0;
    for (const char *p = argv[i]; *p; p++)
      quote |= *p == ' ' || *p == '\t';
    if (!*argv[i])
      quote = 1;
    if (n)
      cmd[n++] = ' ';
    if (quote)
      cmd[n++] = '"';
    for (const char *p = argv[i]; *p; p++) {
      if (*p == '"')
        cmd[n++] = '\\';
      n += from_utf8(p, 1, cmd + n, cap - n);
    }
    if (quote)
      cmd[n++] = '"';
  }
  cmd[n] = 0;
  /* HOME_ARGS gives the home area of SuperH: the entry point can write
     its register arguments there. */
  return entry(image, 0, cmd, 5 /* SW_SHOW */ HOME_ARGS);
}

/** Is the first code that runs: gets argc and argv from the stack. */
void __attribute__((noreturn, used)) cerun_start(u32 *sp) {
  int argc = (int)sp[0];
  char **argv = (char **)(sp + 1);
  sys1(NR_exit_group, cerun_main(argc, argv));
  __builtin_unreachable();
}

#if defined(__arm__)
__asm__(".text\n.globl _start\n_start:\n"
        "  mov r0, sp\n"
        "  bic sp, sp, #7\n"
        "  bl cerun_start\n");
#elif defined(__i386__)
__asm__(".text\n.globl _start\n_start:\n"
        "  mov %esp, %eax\n"
        "  and $-16, %esp\n"
        "  sub $12, %esp\n"
        "  push %eax\n"
        "  call cerun_start\n");
#elif defined(__mips__)
__asm__(".text\n.globl __start\n.set noreorder\n__start:\n"
        "  move $4, $sp\n"
        "  addiu $sp, $sp, -32\n"
        "  la $25, cerun_start\n"
        "  jalr $25\n"
        "  nop\n");
#elif defined(__sh__)
__asm__(".text\n.globl _start\n_start:\n"
        "  mov r15, r4\n"
        "  mov.l 1f, r0\n"
        "  jsr @r0\n"
        "  nop\n"
        "  .balign 4\n"
        "1: .long cerun_start\n");
#endif
