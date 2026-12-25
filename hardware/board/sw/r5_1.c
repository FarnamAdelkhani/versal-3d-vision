// Cortex-R5F core 1: finds the nearest object in every depth picture. SPDX-License-Identifier: Apache-2.0
#include <string.h>
#include "r5.h"

int main(void) {
    while (S->core[CORE_A72_0].alive != MAGIC) {}
    static uint16_t row[MAX_W];
    static uint8_t count[64];
    uint32_t seen = 0;
    for (uint32_t idle = 0;; ++idle) {
        if ((idle & 0x3FFFF) == 0) beat(CORE_R5_1);
        const uint32_t frame = S->frame;
        if (frame == seen) continue;
        barrier();
        const uint32_t start = cycles(), w = S->frame_w, h = S->frame_h;
        const uint8_t *out = (const uint8_t *)(uintptr_t)(OUT_MEM + BANK * S->front);
        uint32_t valid = 0, all = 0, best = 0, where = 0;
        // Cells of 32 x 32 pixels, sampled every fourth pixel and row. A cell counts at a distance when a quarter of its
        // samples lie at that disparity or nearer, so stray pixels cannot raise it.
        for (uint32_t cy = 0; cy + 32 <= h; cy += 32) {
            static uint8_t bins[MAX_W / 32][64];
            memset(bins, 0, sizeof bins);
            for (uint32_t y = cy; y < cy + 32; y += 4) {
                memcpy(row, out + y * 3 * w, 2 * w);
                for (uint32_t x = 0; x < w; x += 4) { const uint32_t d = row[x]; all++; if (d) { valid++; bins[x / 32][d >> 5 & 63]++; } }
            }
            for (uint32_t cx = 0; cx < w / 32; ++cx) {
                memcpy(count, bins[cx], 64);
                uint32_t sum = 0; int b = 63;
                for (; b >= 0; --b) if ((sum += count[b]) >= 16) break;
                if (b >= 0 && (uint32_t)b * 32 + 16 > best) { best = (uint32_t)b * 32 + 16; where = (cy + 16) << 16 | (cx * 32 + 16); }
            }
        }
        S->valid_permille = all ? valid * 1000 / all : 0; S->nearest_x16 = best; S->nearest_xy = where;
        S->scan_cycles = cycles() - start;
        beat(CORE_R5_1);
        barrier();
        S->seen_frame = seen = frame;
    }
}
