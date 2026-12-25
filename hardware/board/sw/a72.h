// Small helpers for the Cortex-A72 programs. SPDX-License-Identifier: Apache-2.0
#pragma once
#include "shared.h"
static inline uint64_t ticks(void) { uint64_t t; __asm__ volatile("isb\n mrs %0, cntpct_el0" : "=r"(t)); return t; }
static inline void barrier(void) { __asm__ volatile("dsb sy" ::: "memory"); }
static inline uint32_t midr(void) { uint64_t v; __asm__("mrs %0, midr_el1" : "=r"(v)); return (uint32_t)v; }
static inline uint32_t mpidr(void) { uint64_t v; __asm__("mrs %0, mpidr_el1" : "=r"(v)); return (uint32_t)v; }
static inline void clean(const void *p, size_t bytes) {
    for (uintptr_t a = (uintptr_t)p & ~63ul; a < (uintptr_t)p + bytes; a += 64) __asm__ volatile("dc cvac, %0" ::"r"(a));
    barrier();
}
static inline void discard(const void *p, size_t bytes) {
    for (uintptr_t a = (uintptr_t)p & ~63ul; a < (uintptr_t)p + bytes; a += 64) __asm__ volatile("dc civac, %0" ::"r"(a));
    barrier();
}
typedef struct { float x, y, z, w; } vec4;
