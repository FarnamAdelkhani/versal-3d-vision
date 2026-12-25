// Small helpers for the Cortex-R5F programs. SPDX-License-Identifier: Apache-2.0
#pragma once
#include "shared.h"
static inline uint32_t cycles(void) { uint32_t v; __asm__ volatile("mrc p15, 0, %0, c9, c13, 0" : "=r"(v)); return v; }
static inline void barrier(void) { __asm__ volatile("dsb" ::: "memory"); }
static inline uint32_t midr(void) { uint32_t v; __asm__("mrc p15, 0, %0, c0, c0, 0" : "=r"(v)); return v; }
// Repeats its identity because core 0 may clear shared memory after this core has started.
static inline void beat(int core) { S->core[core].id = midr(); S->core[core].beat++; S->core[core].alive = MAGIC; }
