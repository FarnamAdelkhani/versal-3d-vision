// Cortex-R5F core 0: supervisor. Stops a stalled kernel run and shows one heartbeat LED per processor core.
// SPDX-License-Identifier: Apache-2.0
#include "r5.h"

#define LEDS ((volatile uint32_t *)0xA6000000u)         // AXI GPIO in the fabric: data, direction
#define LIMIT 120000000u                                // cycles, about 0.2 s at 600 MHz; a full frame takes about 12 ms

int main(void) {
    while (S->core[CORE_A72_0].alive != MAGIC) {}
    LEDS[1] = 0;
    uint32_t run = 0, started = 0, longest = 0, blink = cycles(), led = 0, last[CORES] = {0};
    for (;;) {
        const uint32_t now = cycles(), busy = S->busy;
        if (busy != run) {
            const uint32_t held = now - started;
            if ((run & 1) && held <= LIMIT && held > longest && !S->trip) S->longest_busy_cycles = longest = held;
            run = busy; started = now;
            if (!(busy & 1) && S->trip) { barrier(); S->trip = 0; }
        } else if ((busy & 1) && now - started > LIMIT && !S->trip) { S->trips++; barrier(); S->trip = 1; }
        if (now - blink > 150000000u) {
            blink = now;
            beat(CORE_R5_0);
            for (int c = 0; c < CORES; ++c) { const uint32_t b = S->core[c].beat; if (b != last[c]) led ^= 1u << c; last[c] = b; }
            LEDS[0] = led; S->led = led;
        }
    }
}
