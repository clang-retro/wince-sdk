/*
 * sync.c - the __sync_* atomic routines for Windows CE on ARMv4, ARMv5, SH-3
 * and SH-4.
 *
 * These processors have no atomic read-modify-write instructions, so the
 * compiler calls these routines for atomic operations. Each routine is a
 * compare-and-swap loop on InterlockedCompareExchange of coredll.dll, which
 * the Windows CE kernel makes atomic. Operations on 1 and 2 bytes change
 * the bytes in their aligned 32-bit word.
 *
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

#include <stdint.h>

/* InterlockedCompareExchange of coredll.dll: if *dest is comparand, sets
 * *dest to exchange. Returns the old value of *dest. */
long InterlockedCompareExchange(volatile long *dest, long exchange, long comparand);

/* Compares and swaps a 32-bit word. Returns the old value. */
static inline uint32_t
cas32(volatile uint32_t *p, uint32_t expected, uint32_t desired)
{
    return (uint32_t)InterlockedCompareExchange((volatile long *)p, (long)desired,
                                                (long)expected);
}

/* Compares and swaps a value of 1 or 2 bytes (size) in its aligned word.
 * Returns the old value. */
static uint32_t
cas_small(volatile void *ptr, unsigned size, uint32_t expected, uint32_t desired)
{
    uintptr_t          addr = (uintptr_t)ptr;
    volatile uint32_t *word = (volatile uint32_t *)(addr & ~(uintptr_t)3);
    unsigned           shift = (unsigned)(addr & 3) * 8; /* little-endian */
    uint32_t           mask = (size == 1 ? 0xffU : 0xffffU) << shift;
    for (;;) {
        uint32_t old = *word;
        uint32_t cur = (old & mask) >> shift;
        if (cur != expected)
            return cur;
        uint32_t next = (old & ~mask) | ((desired << shift) & mask);
        if (cas32(word, old, next) == old)
            return cur;
    }
}

/* Compares and swaps a value of 1, 2 or 4 bytes. Returns the old value. */
static inline uint32_t
cas_any(volatile void *ptr, unsigned size, uint32_t expected, uint32_t desired)
{
    if (size == 4)
        return cas32((volatile uint32_t *)ptr, expected, desired);
    return cas_small(ptr, size, expected, desired);
}

/* Reads a value of 1, 2 or 4 bytes. */
static inline uint32_t
load_any(volatile void *ptr, unsigned size)
{
    if (size == 1)
        return *(volatile uint8_t *)ptr;
    if (size == 2)
        return *(volatile uint16_t *)ptr;
    return *(volatile uint32_t *)ptr;
}

/* The operations of the fetch-and-op routines. */
enum op { OP_ADD, OP_SUB, OP_AND, OP_OR, OP_XOR, OP_NAND, OP_SWAP, OP_MIN, OP_MAX, OP_UMIN, OP_UMAX };

/* Applies an operation to two values of a size. Signed comparisons use the
 * sign of the value at its size. */
static inline uint32_t
apply(enum op op, uint32_t a, uint32_t b, unsigned size)
{
    unsigned bits = size * 8;
    int32_t  sa = (int32_t)(a << (32 - bits)) >> (32 - bits);
    int32_t  sb = (int32_t)(b << (32 - bits)) >> (32 - bits);
    uint32_t mask = bits == 32 ? 0xffffffffU : (1U << bits) - 1;
    a &= mask;
    b &= mask;
    switch (op) {
    case OP_ADD:
        return a + b;
    case OP_SUB:
        return a - b;
    case OP_AND:
        return a & b;
    case OP_OR:
        return a | b;
    case OP_XOR:
        return a ^ b;
    case OP_NAND:
        return ~(a & b);
    case OP_SWAP:
        return b;
    case OP_MIN:
        return sa < sb ? a : b;
    case OP_MAX:
        return sa > sb ? a : b;
    case OP_UMIN:
        return a < b ? a : b;
    case OP_UMAX:
        return a > b ? a : b;
    }
    return a;
}

/* Applies an operation atomically. Returns the old value. */
static uint32_t
fetch_op(volatile void *ptr, unsigned size, enum op op, uint32_t val)
{
    uint32_t mask = size == 4 ? 0xffffffffU : (1U << (size * 8)) - 1;
    for (;;) {
        uint32_t old = load_any(ptr, size);
        uint32_t next = apply(op, old, val, size) & mask;
        if (cas_any(ptr, size, old, next) == old)
            return old;
    }
}

/*
 * The routines have C names of their own and the __sync_ names as assembler
 * labels, because clang does not let C code define its builtin functions.
 */
#define DEFINE_FETCH(name, op, size, type)                                     \
    type sync_fetch_and_##name##_##size(volatile type *p, type v)              \
        __asm__("__sync_fetch_and_" #name "_" #size);                          \
    /* Applies the operation and returns the old value. */                     \
    type sync_fetch_and_##name##_##size(volatile type *p, type v)              \
    {                                                                          \
        return (type)fetch_op(p, size, op, (uint32_t)v);                       \
    }

#define DEFINE_OP_FETCH(name, op, size, type)                                  \
    type sync_##name##_and_fetch_##size(volatile type *p, type v)              \
        __asm__("__sync_" #name "_and_fetch_" #size);                          \
    /* Applies the operation and returns the new value. */                     \
    type sync_##name##_and_fetch_##size(volatile type *p, type v)              \
    {                                                                          \
        return (type)apply(op, fetch_op(p, size, op, (uint32_t)v), (uint32_t)v, \
                           size);                                              \
    }

#define DEFINE_SIZE(size, type)                                                \
    DEFINE_FETCH(add, OP_ADD, size, type)                                      \
    DEFINE_FETCH(sub, OP_SUB, size, type)                                      \
    DEFINE_FETCH(and, OP_AND, size, type)                                      \
    DEFINE_FETCH(or, OP_OR, size, type)                                        \
    DEFINE_FETCH(xor, OP_XOR, size, type)                                      \
    DEFINE_FETCH(nand, OP_NAND, size, type)                                    \
    DEFINE_FETCH(min, OP_MIN, size, type)                                      \
    DEFINE_FETCH(max, OP_MAX, size, type)                                      \
    DEFINE_FETCH(umin, OP_UMIN, size, type)                                    \
    DEFINE_FETCH(umax, OP_UMAX, size, type)                                    \
    DEFINE_OP_FETCH(add, OP_ADD, size, type)                                   \
    DEFINE_OP_FETCH(sub, OP_SUB, size, type)                                   \
    DEFINE_OP_FETCH(and, OP_AND, size, type)                                   \
    DEFINE_OP_FETCH(or, OP_OR, size, type)                                     \
    DEFINE_OP_FETCH(xor, OP_XOR, size, type)                                   \
    DEFINE_OP_FETCH(nand, OP_NAND, size, type)                                 \
    DEFINE_FETCH(swap, OP_SWAP, size, type)                                    \
    type sync_lock_test_and_set_##size(volatile type *p, type v)               \
        __asm__("__sync_lock_test_and_set_" #size);                            \
    /* Sets the value and returns the old value. */                            \
    type sync_lock_test_and_set_##size(volatile type *p, type v)               \
    {                                                                          \
        return (type)fetch_op(p, size, OP_SWAP, (uint32_t)v);                  \
    }                                                                          \
    type sync_val_compare_and_swap_##size(volatile type *p, type e, type d)    \
        __asm__("__sync_val_compare_and_swap_" #size);                         \
    /* Compares and swaps. Returns the old value. */                           \
    type sync_val_compare_and_swap_##size(volatile type *p, type e, type d)    \
    {                                                                          \
        return (type)cas_any(p, size, (uint32_t)e, (uint32_t)d);               \
    }                                                                          \
    _Bool sync_bool_compare_and_swap_##size(volatile type *p, type e, type d)  \
        __asm__("__sync_bool_compare_and_swap_" #size);                        \
    /* Compares and swaps. Returns 1 when the swap occurred. */                \
    _Bool sync_bool_compare_and_swap_##size(volatile type *p, type e, type d)  \
    {                                                                          \
        return (type)cas_any(p, size, (uint32_t)e, (uint32_t)d) == e;          \
    }

DEFINE_SIZE(1, uint8_t)
DEFINE_SIZE(2, uint16_t)
DEFINE_SIZE(4, uint32_t)

/* A full memory barrier. ARMv4, ARMv5 and SuperH Windows CE devices have one
 * processor, so only the compiler must not move memory operations. */
void sync_synchronize(void) __asm__("__sync_synchronize");

void
sync_synchronize(void)
{
    __asm__ __volatile__("" ::: "memory");
}
