// Cortex-A72 core 1: Ethernet link and chip temperature. SPDX-License-Identifier: Apache-2.0
#include "a72.h"
#include "net.h"

static void beat(void) {
    const float c = (float)(int16_t)*(volatile uint32_t *)0xF1271030ul / 128.0f;       // SysMon's hottest on-chip sensor
    S->celsius = c; if (c > S->hottest) S->hottest = c;
    S->core[CORE_A72_1].beat++; S->core[CORE_A72_1].id = midr(); S->core[CORE_A72_1].alive = MAGIC;
}
int main(void) {
    while (S->core[CORE_A72_0].alive != MAGIC) {}
    net_init();
    for (uint32_t idle = 0;; ++idle) { if ((idle & 0x3FFFF) == 0) beat(); net_poll(); }
}
