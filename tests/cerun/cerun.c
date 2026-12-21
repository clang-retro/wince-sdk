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

static int close_object(void *h);

/** Closes a handle: a synchronization object, or a Linux descriptor. */
static int CloseHandle(void *h) {
  if (close_object(h))
    return 1;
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

/* ---------------------------------------------------------------------- */
/* Threads, synchronization objects and TLS.                               */
/* ---------------------------------------------------------------------- */

/*
 * cerun runs the threads of the program one at a time (cooperative
 * threads). A thread runs until it waits: in WaitForSingleObject, Sleep,
 * EnterCriticalSection of a section that another thread owns, or when it
 * ends. Then the next thread that is ready runs. cerun_switch saves the
 * callee-saved registers of the thread on its stack and changes stacks.
 *
 * The kernel data page of Windows CE (at 0xffffc800 on ARM, otherwise
 * 0x5800) has the identifier of the current thread. cerun maps the page and
 * writes the identifier at each change of thread.
 */

#define MAX_THREADS 32
#define THREAD_STACK (256 * 1024)
#define WAIT_TIMEOUT 0x102u
#define INFINITE 0xffffffffu

struct thread {
  u32 sp;           /* the saved stack pointer of a thread that does not run */
  int used;         /* the slot is in use */
  int done;         /* the thread ended */
  u32 id;           /* the thread identifier */
  u32 exit_code;    /* the exit code, when done */
  u32 (*fn)(void *arg HOME_AREA); /* the thread function */
  void *arg;        /* its argument */
  void *stack;      /* the stack (0 for the main thread) */
  void *tls[64];    /* the TLS slots */
};

static struct thread threads[MAX_THREADS];
static struct thread *cur = &threads[0];
static u64 tls_used = 0xf; /* Windows CE keeps the first slots for itself */
static u32 progress;        /* changes when a waiting thread can continue */

void cerun_switch(u32 *save_sp, u32 new_sp);

#if defined(__arm__)
__asm__(".text\n.globl cerun_switch\n.type cerun_switch,%function\n"
        "cerun_switch:\n"
        "  push {r4-r11, lr}\n"
        "  str sp, [r0]\n"
        "  mov sp, r1\n"
        "  pop {r4-r11, pc}\n");
#define SWITCH_WORDS 9 /* r4-r11, lr */
#elif defined(__i386__)
__asm__(".text\n.globl cerun_switch\n"
        "cerun_switch:\n"
        "  mov 4(%esp), %eax\n"
        "  mov 8(%esp), %edx\n"
        "  push %ebp\n  push %ebx\n  push %esi\n  push %edi\n"
        "  mov %esp, (%eax)\n"
        "  mov %edx, %esp\n"
        "  pop %edi\n  pop %esi\n  pop %ebx\n  pop %ebp\n"
        "  ret\n");
#define SWITCH_WORDS 5 /* edi, esi, ebx, ebp, return address */
#elif defined(__mips__)
__asm__(".text\n.globl cerun_switch\n.set push\n.set noreorder\n"
        "cerun_switch:\n"
        "  addiu $sp, $sp, -40\n"
        "  sw $16, 0($sp)\n  sw $17, 4($sp)\n  sw $18, 8($sp)\n"
        "  sw $19, 12($sp)\n  sw $20, 16($sp)\n  sw $21, 20($sp)\n"
        "  sw $22, 24($sp)\n  sw $23, 28($sp)\n  sw $30, 32($sp)\n"
        "  sw $31, 36($sp)\n"
        "  sw $sp, 0($4)\n"
        "  move $sp, $5\n"
        "  lw $16, 0($sp)\n  lw $17, 4($sp)\n  lw $18, 8($sp)\n"
        "  lw $19, 12($sp)\n  lw $20, 16($sp)\n  lw $21, 20($sp)\n"
        "  lw $22, 24($sp)\n  lw $23, 28($sp)\n  lw $30, 32($sp)\n"
        "  lw $31, 36($sp)\n"
        "  jr $31\n"
        "  addiu $sp, $sp, 40\n"
        ".set pop\n");
#define SWITCH_WORDS 10 /* s0-s7, fp, ra */
#elif defined(__sh__)
__asm__(".text\n.globl cerun_switch\n"
        "cerun_switch:\n"
        "  sts.l pr, @-r15\n"
        "  mov.l r14, @-r15\n  mov.l r13, @-r15\n  mov.l r12, @-r15\n"
        "  mov.l r11, @-r15\n  mov.l r10, @-r15\n  mov.l r9, @-r15\n"
        "  mov.l r8, @-r15\n"
        "  sts.l mach, @-r15\n  sts.l macl, @-r15\n"
        "  mov.l r15, @r4\n"
        "  mov r5, r15\n"
        "  lds.l @r15+, macl\n  lds.l @r15+, mach\n"
        "  mov.l @r15+, r8\n  mov.l @r15+, r9\n  mov.l @r15+, r10\n"
        "  mov.l @r15+, r11\n  mov.l @r15+, r12\n  mov.l @r15+, r13\n"
        "  mov.l @r15+, r14\n"
        "  lds.l @r15+, pr\n"
        "  rts\n"
        "  nop\n");
#define SWITCH_WORDS 10 /* macl, mach, r8-r14, pr */
#endif

#if defined(__arm__)
#define KDATA_PAGE 0xffffc000u
#else
#define KDATA_PAGE 0x00005000u
#endif
#define KDATA_CURTHREAD (KDATA_PAGE + 0x800 + 0x004 + 4)
#define KDATA_CURPROC (KDATA_PAGE + 0x800 + 0x004 + 8)

static int kdata_mapped;

/** Maps the kernel data page and sets the process and thread identifiers. */
static void init_threads(void) {
  threads[0].used = 1;
  threads[0].id = 0x100;
  kdata_mapped = map_mem(KDATA_PAGE, 4096, 1) != 0;
  if (kdata_mapped) {
    *(volatile u32 *)KDATA_CURPROC = 0x42;
    *(volatile u32 *)KDATA_CURTHREAD = cur->id;
  } else {
    /* GetCurrentThreadId and GetCurrentProcessId of the program read this
       page. On x86, MIPS and SuperH it is below 64 KiB, which Linux refuses
       when vm.mmap_min_addr is larger than 0x5000. */
    msg("cerun: warning: cannot map the kernel data page at 0x%x; "
        "set vm.mmap_min_addr to 4096 or less\n", KDATA_PAGE);
  }
}

/** Runs thread t: saves the current thread and continues t. */
static void run_thread(struct thread *t) {
  struct thread *old = cur;
  if (t == old)
    return;
  cur = t;
  if (kdata_mapped)
    *(volatile u32 *)KDATA_CURTHREAD = t->id;
  cerun_switch(&old->sp, t->sp);
}

/** Returns the next thread after the current one that has not ended, or 0. */
static struct thread *next_thread(void) {
  int i = (int)(cur - threads);
  for (int n = 1; n < MAX_THREADS; n++) {
    struct thread *t = &threads[(i + n) % MAX_THREADS];
    if (t->used && !t->done)
      return t;
  }
  return 0;
}

static int timed_waits; /* the threads in a wait with a time limit */

/** Waits until ready(obj) is true or ms milliseconds pass. Other threads
    run while the current one waits. Returns 1 when ready, 0 on timeout. A
    wait for ever that no thread can end stops cerun. */
static int wait_for(int (*ready)(void *), void *obj, u32 ms) {
  u32 start = GetTickCount();
  u32 seen = progress;
  int rounds = 0, result = 1;
  if (ms != INFINITE)
    timed_waits++;
  while (!ready(obj)) {
    if (ms != INFINITE && GetTickCount() - start >= ms) {
      result = 0;
      break;
    }
    struct thread *t = next_thread();
    if (t)
      run_thread(t);
    if (progress != seen) {
      seen = progress;
      rounds = 0;
      continue;
    }
    /* All of the threads ran without a change. Only time can help: if no
       thread waits with a time limit, no thread can end the wait. */
    if (t && ++rounds <= 2 * MAX_THREADS)
      continue;
    if (!timed_waits)
      fail("deadlock: all of the threads wait for ever", 0);
    struct l_timespec ts = {0, 1000000};
    sys2(NR_nanosleep, &ts, 0);
  }
  if (ms != INFINITE)
    timed_waits--;
  if (result)
    progress++;
  return result;
}

/** Ends the current thread with an exit code and runs another thread. */
static void __attribute__((noreturn)) end_thread(u32 code) {
  cur->done = 1;
  cur->exit_code = code;
  progress++;
  struct thread *t = next_thread();
  if (!t)
    sys1(NR_exit_group, code);
  /* The stack of an ended thread stays: the thread does not run again. */
  run_thread(t);
  fail("an ended thread ran", 0);
}

/** Is the first code of a new thread: calls its function, then ends it. */
static void __attribute__((noreturn, used)) thread_start(void) {
  end_thread(cur->fn(cur->arg HOME_ARGS));
}

/* The synchronization objects: events, semaphores and threads. Their
   handles are OBJ_BASE + 4 * index. */
#define MAX_OBJECTS 256
#define OBJ_BASE 0x100000u
enum { OBJ_FREE, OBJ_EVENT, OBJ_SEMAPHORE, OBJ_THREAD };

struct object {
  int kind;
  int manual;       /* an event that stays signalled until a reset */
  s32 count;        /* event: 1 when signalled; semaphore: the count */
  s32 max;          /* semaphore: the largest count */
  struct thread *thread; /* thread: the thread */
};

static struct object objects[MAX_OBJECTS];

/** Returns the object of a handle, or 0. */
static struct object *handle_object(void *h) {
  u32 i = ((u32)h - OBJ_BASE) / 4;
  if ((u32)h < OBJ_BASE || i >= MAX_OBJECTS || objects[i].kind == OBJ_FREE)
    return 0;
  return &objects[i];
}

/** Makes an object of a kind. Returns it, or 0. */
static struct object *new_object(int kind) {
  for (u32 i = 0; i < MAX_OBJECTS; i++)
    if (objects[i].kind == OBJ_FREE) {
      objects[i] = (struct object){kind, 0, 0, 0, 0};
      return &objects[i];
    }
  last_error = 8; /* ERROR_NOT_ENOUGH_MEMORY */
  return 0;
}

/** Returns the handle of an object. */
static void *object_handle(struct object *o) {
  return (void *)(OBJ_BASE + (u32)(o - objects) * 4);
}

/** Makes a thread that runs fn(arg). */
static void *CreateThread(void *sa, usize stack, void *fn, void *arg HOME_AREA,
                          u32 flags, u32 *id) {
  (void)sa, (void)stack, (void)flags;
  struct thread *t = 0;
  for (int i = 1; i < MAX_THREADS && !t; i++)
    if (!threads[i].used)
      t = &threads[i];
  u8 *mem = t ? map_mem(0, THREAD_STACK, 0) : 0;
  struct object *o = mem ? new_object(OBJ_THREAD) : 0;
  if (!o) {
    if (mem)
      sys2(NR_munmap, mem, THREAD_STACK);
    last_error = 8; /* ERROR_NOT_ENOUGH_MEMORY */
    return 0;
  }
  static u32 next_id = 0x104;
  *t = (struct thread){0};
  t->used = 1;
  t->id = next_id;
  next_id += 4;
  t->fn = (u32(*)(void *arg HOME_AREA))fn;
  t->arg = arg;
  t->stack = mem;
  /* The first switch to the thread "returns" to thread_start. Below its
     return address are the callee-saved registers, 0. */
  u32 *sp = (u32 *)(mem + THREAD_STACK - 64);
#if defined(__i386__)
  sp -= 1; /* thread_start sees an aligned stack and a return address */
#endif
  *--sp = (u32)thread_start;
  for (int i = 1; i < SWITCH_WORDS; i++)
    *--sp = 0;
  t->sp = (u32)sp;
  o->thread = t;
  if (id)
    *id = t->id;
  return object_handle(o);
}

/** Ends the current thread. */
static void ExitThread(u32 code) { end_thread(code); }

/** Gives the exit code of a thread, or STILL_ACTIVE (259). */
static int GetExitCodeThread(void *h, u32 *code) {
  struct object *o = handle_object(h);
  if (!o || o->kind != OBJ_THREAD) {
    last_error = 6; /* ERROR_INVALID_HANDLE */
    return 0;
  }
  *code = o->thread->done ? o->thread->exit_code : 259;
  return 1;
}

/** Makes an event. */
static void *CreateEventW(void *sa, int manual, int initial, const wchar *name) {
  (void)sa, (void)name;
  struct object *o = new_object(OBJ_EVENT);
  if (!o)
    return 0;
  o->manual = manual;
  o->count = initial != 0;
  return object_handle(o);
}

/** Sets (3), resets (2) or pulses (1) an event, as SetEvent, ResetEvent and
    PulseEvent do. */
static int EventModify(void *h, u32 func) {
  struct object *o = handle_object(h);
  if (!o || o->kind != OBJ_EVENT) {
    last_error = 6; /* ERROR_INVALID_HANDLE */
    return 0;
  }
  if (func == 1) {
    /* A pulse frees the threads that wait: let them see the event once. */
    o->count = 1;
    progress++;
    struct thread *t = next_thread();
    if (t)
      run_thread(t);
    o->count = 0;
  } else {
    o->count = func == 3;
    progress++;
  }
  return 1;
}

/** Makes a semaphore. */
static void *CreateSemaphoreW(void *sa, s32 initial, s32 max, const wchar *name) {
  (void)sa, (void)name;
  if (initial < 0 || max <= 0 || initial > max) {
    last_error = 87; /* ERROR_INVALID_PARAMETER */
    return 0;
  }
  struct object *o = new_object(OBJ_SEMAPHORE);
  if (!o)
    return 0;
  o->count = initial;
  o->max = max;
  return object_handle(o);
}

/** Adds n to the count of a semaphore. */
static int ReleaseSemaphore(void *h, s32 n, s32 *prev) {
  struct object *o = handle_object(h);
  if (!o || o->kind != OBJ_SEMAPHORE) {
    last_error = 6; /* ERROR_INVALID_HANDLE */
    return 0;
  }
  if (n <= 0 || o->count + n > o->max) {
    last_error = 298; /* ERROR_TOO_MANY_POSTS */
    return 0;
  }
  if (prev)
    *prev = o->count;
  o->count += n;
  progress++;
  return 1;
}

/** Returns 1 if the object is signalled, and takes it (an automatic event
    resets, a semaphore count goes down). */
static int object_ready(void *p) {
  struct object *o = p;
  switch (o->kind) {
  case OBJ_EVENT:
    if (!o->count)
      return 0;
    if (!o->manual)
      o->count = 0;
    return 1;
  case OBJ_SEMAPHORE:
    if (o->count <= 0)
      return 0;
    o->count--;
    return 1;
  case OBJ_THREAD:
    return o->thread->done;
  }
  return 1;
}

/** Waits for an event, a semaphore or a thread. Other handles (files) are
    always signalled. */
static u32 WaitForSingleObject(void *h, u32 ms) {
  struct object *o = handle_object(h);
  if (!o)
    return 0;
  return wait_for(object_ready, o, ms) ? 0 : WAIT_TIMEOUT;
}

/** Is never ready: a Sleep waits for its time limit only. */
static int never_ready(void *p) {
  (void)p;
  return 0;
}

/** Waits ms milliseconds. The other threads run in the time. */
static void Sleep(u32 ms) {
  if (ms == INFINITE)
    fail("Sleep(INFINITE)", 0);
  if (ms == 0) {
    struct thread *t = next_thread();
    if (t)
      run_thread(t);
    return;
  }
  wait_for(never_ready, 0, ms);
}

/** Closes a synchronization object. Returns 0 if h is not one. */
static int close_object(void *h) {
  struct object *o = handle_object(h);
  if (!o)
    return 0;
  o->kind = OBJ_FREE;
  return 1;
}

/** Allocates a TLS slot. Slots 0 to 3 are reserved, as on Windows CE. */
static u32 TlsAlloc(void) {
  for (u32 i = 0; i < 64; i++)
    if (!(tls_used & (1ull << i))) {
      tls_used |= 1ull << i;
      for (int t = 0; t < MAX_THREADS; t++)
        threads[t].tls[i] = 0;
      return i;
    }
  return 0xffffffffu;
}

/** Frees a TLS slot. */
static int TlsFree(u32 i) {
  if (i >= 64)
    return 0;
  tls_used &= ~(1ull << i);
  return 1;
}

/** Returns the value of a TLS slot of the current thread. */
static void *TlsGetValue(u32 i) {
  last_error = 0;
  return i < 64 ? cur->tls[i] : 0;
}

/** Sets the value of a TLS slot of the current thread. */
static int TlsSetValue(u32 i, void *v) {
  if (i >= 64)
    return 0;
  cur->tls[i] = v;
  return 1;
}

/* A critical section of Windows CE has five words. cerun keeps the
   recursion count in the first word and the owner thread in the second. */
struct cs {
  u32 count;
  u32 owner;
  u32 unused[3];
};

/** Initializes a critical section. */
static void InitializeCriticalSection(struct cs *cs) { *cs = (struct cs){0}; }
/** Deletes a critical section: does nothing. */
static void DeleteCriticalSection(struct cs *cs) { (void)cs; }

/** Returns 1 if the current thread can own the critical section, and owns
    it. */
static int cs_take(void *p) {
  struct cs *cs = p;
  if (cs->count && cs->owner != cur->id)
    return 0;
  cs->owner = cur->id;
  cs->count++;
  return 1;
}

/** Enters a critical section; waits while another thread owns it. */
static void EnterCriticalSection(struct cs *cs) { wait_for(cs_take, cs, INFINITE); }
/** Leaves a critical section. */
static void LeaveCriticalSection(struct cs *cs) {
  if (cs->count && --cs->count == 0) {
    cs->owner = 0;
    progress++;
  }
}
/** Enters a critical section if no other thread owns it. */
static int TryEnterCriticalSection(struct cs *cs) { return cs_take(cs); }

/** Gives the next thread a turn. */
static int SwitchToThread(void) {
  struct thread *t = next_thread();
  if (t)
    run_thread(t);
  return t != 0;
}

/** Sets the priority of a thread: does nothing. */
static int SetThreadPriority(void *h, s32 priority) {
  (void)h, (void)priority;
  return 1;
}

/** Fills SYSTEM_INFO: one processor and 4 KB pages. */
static void GetSystemInfo(u32 *si) {
  for (int i = 0; i < 9; i++)
    si[i] = 0;
  si[1] = 4096;       /* dwPageSize */
  si[2] = 0x10000;    /* lpMinimumApplicationAddress */
  si[3] = 0x7fffffff; /* lpMaximumApplicationAddress */
  si[4] = 1;          /* dwActiveProcessorMask */
  si[5] = 1;          /* dwNumberOfProcessors */
  si[7] = 0x10000;    /* dwAllocationGranularity */
}

/** Fails: cerun has no message tables. */
static u32 FormatMessageW(u32 flags, const void *src, u32 id, u32 lang HOME_AREA,
                          wchar *buf, u32 size, void *args) {
  (void)flags, (void)src, (void)id, (void)lang, (void)buf, (void)size;
  (void)args;
  last_error = 317; /* ERROR_MR_MID_NOT_FOUND */
  return 0;
}

/** Fails: cerun has no devices. */
static int DeviceIoControl(void *h, u32 code, void *in, u32 in_size HOME_AREA,
                           void *out, u32 out_size, u32 *done, void *ov) {
  (void)h, (void)code, (void)in, (void)in_size, (void)out, (void)out_size;
  (void)done, (void)ov;
  last_error = 50; /* ERROR_NOT_SUPPORTED */
  return 0;
}

/** Gives the directory for temporary files: "\Temp\". */
static u32 GetTempPathW(u32 size, wchar *buf) {
  static const char temp[] = "\\Temp\\";
  u32 n = sizeof(temp) - 1;
  if (size <= n)
    return n + 1;
  for (u32 i = 0; i <= n; i++)
    buf[i] = (wchar)temp[i];
  return n;
}

/** Sets the times of a file: cerun keeps them, so it does nothing. */
static int SetFileTime(void *h, const void *created, const void *accessed,
                       const void *written) {
  (void)created, (void)accessed, (void)written;
  if (handle_fd(h) < 0) {
    last_error = 6; /* ERROR_INVALID_HANDLE */
    return 0;
  }
  return 1;
}

/** Ends the process with an exit code. */
static int TerminateProcess(void *process, u32 code) {
  (void)process;
  sys1(NR_exit_group, code);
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
    F(CreateEventW),
    F(CreateFileW),
    F(CreateProcessW),
    F(CreateSemaphoreW),
    F(CreateThread),
    F(DeleteCriticalSection),
    F(DeleteFileW),
    F(DeviceIoControl),
    F(EnterCriticalSection),
    F(EventModify),
    F(ExitThread),
    F(FindClose),
    F(FindFirstFileW),
    F(FindNextFileW),
    F(FlushFileBuffers),
    F(FormatMessageW),
    F(FreeLibrary),
    F(GetDiskFreeSpaceExW),
    F(GetExitCodeThread),
    F(GetFileAttributesW),
    F(GetFileInformationByHandle),
    F(GetFileSize),
    F(GetLastError),
    F(GetModuleFileNameW),
    F(GetModuleHandleW),
    F(GetProcAddressW),
    F(GetProcessHeap),
    F(GetStdioPathW),
    F(GetSystemInfo),
    F(GetSystemTime),
    F(GetTempPathW),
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
    F(ReleaseSemaphore),
    F(RemoveDirectoryW),
    F(SetEndOfFile),
    F(SetFileAttributesW),
    F(SetFilePointer),
    F(SetFileTime),
    F(SetLastError),
    F(SetStdioPathW),
    F(SetThreadPriority),
    F(Sleep),
    F(SwitchToThread),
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
  init_threads();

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
