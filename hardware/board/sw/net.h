// Minimal Ethernet for the VMK180, run by Cortex-A72 core 1: ARP, ping and a small UDP protocol
// that gives one PC the same access to the shared block as JTAG, at gigabit speed.
// Meant for a direct cable. There is no encryption or login. Host side: scripts/board.js.
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <string.h>
#include "a72.h"

#define NET_IP   0xA9FE4DB4u                             // 169.254.77.180, link-local: no PC setup needed
#define NET_PORT 47778u
#define NET_MAGIC 0x54454E44u                            // "DNET"
#define CHUNK    1440u
enum { OP_STATE = 1, OP_WRITE = 2, OP_READ = 3, OP_RUN = 4, OP_REPLY = 0x80 };

// Descriptors and buffers live in the non-cacheable gigabyte, so the controller and core always agree.
#define NET_MEM  0x42000000ul
#define RXN      256u
#define TXN      256u                                    // frames; each uses two descriptors: headers, payload
#define FRAME    1536u
#define RXD      ((volatile uint32_t *)NET_MEM)
#define TXD      ((volatile uint32_t *)(NET_MEM + 0x1000))
#define TXBUF(i) ((uint8_t *)(NET_MEM + 0x10000 + FRAME * (i)))
#define RXBUF(i) ((uint8_t *)(NET_MEM + 0x80000 + FRAME * (i)))

#define GEM(p)   ((volatile uint32_t *)(0xFF0C0000ul + 0x10000ul * (p)))
enum { CTRL = 0, CFG = 1, STAT = 2, DMA = 4, TXSR = 5, RXQ = 6, TXQ = 7, RXSR = 8, INTDIS = 11, MDIO = 13, MACL = 34, MACH = 35, TXQ1 = 0x440 / 4, RXQ1 = 0x480 / 4 };
#define MDC_DIV  0x140000u
#define TX_USED  0x80000000u
#define TX_WRAP  0x40000000u
#define TX_LAST  0x8000u

typedef struct { uint8_t mac[6]; uint32_t ip; uint16_t port; } peer_t;
static const uint8_t MAC[6] = {0x02, 0x43, 0x4F, 0x53, 0x4D, 0x01};
static int port_up = -1;
static uint32_t rx_at, tx_at;
static struct { peer_t peer; uint32_t id, seq; int known, waiting; } job;
static struct { peer_t peer; uint32_t id, addr, left; } stream[8];                  // ranges being sent
static uint32_t stream_at;

static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t get32(const uint8_t *p) { return (uint32_t)get16(p) << 16 | get16(p + 2); }
static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put32(uint8_t *p, uint32_t v) { put16(p, v >> 16); put16(p + 2, v); }

static uint32_t mdio(uint32_t phy, uint32_t reg, int write, uint32_t v) {      // both PHYs hang off controller 0
    const uint64_t end = ticks() + 100000;                                     // 1 ms
    while (!(GEM(0)[STAT] & 4)) if (ticks() > end) return 0xFFFF;
    GEM(0)[MDIO] = (write ? 0x50020000u : 0x60020000u) | phy << 23 | reg << 18 | v;
    barrier();
    while (!(GEM(0)[STAT] & 4)) if (ticks() > end) return 0xFFFF;
    return GEM(0)[MDIO] & 0xFFFF;
}
static void ext_select(uint32_t phy, uint32_t reg) { mdio(phy, 13, 1, 0x1F); mdio(phy, 14, 1, reg); mdio(phy, 13, 1, 0x401F); }

static void net_init(void) {
    for (int p = 0; p < 2; ++p) { GEM(p)[CTRL] = 0; GEM(p)[INTDIS] = 0xFFFFFFFFu; }
    GEM(0)[CFG] = MDC_DIV; GEM(0)[CTRL] = 0x10;
    for (uint32_t phy = 1; phy <= 2; ++phy) {            // TI DP83867: AMD's delays for this board and TI's strap fix
        ext_select(phy, 0x86); mdio(phy, 14, 1, 0xAB);
        ext_select(phy, 0x31); const uint32_t c = mdio(phy, 14, 0, 0); ext_select(phy, 0x31); mdio(phy, 14, 1, c & ~0x80u);
    }
}
static void gem_start(int p) {
    volatile uint32_t *g = GEM(p);
    for (int k = 0; k < 2; ++k) GEM(k)[CTRL] = k ? 0 : 0x10;
    for (uint32_t i = 0; i < RXN; ++i) { RXD[2 * i + 1] = 0; RXD[2 * i] = (uint32_t)(uintptr_t)RXBUF(i) | (i == RXN - 1 ? 2 : 0); }
    for (uint32_t i = 0; i < 2 * TXN; ++i) { TXD[2 * i] = 0; TXD[2 * i + 1] = TX_USED | (i == 2 * TXN - 1 ? TX_WRAP : 0); }
    rx_at = tx_at = 0; memset(stream, 0, sizeof stream);
    barrier();
    g[CFG] = MDC_DIV | 0x01222402u;                      // checksum check, 64-bit bus, drop FCS, honor pause, gigabit, full duplex
    g[DMA] = (FRAME / 64) << 16 | 0x710;                 // full packet memories, 16-beat bursts, 32-bit descriptors
    g[RXQ1] = 1; g[TXQ1] = 1;                            // second queue off
    g[RXQ] = (uint32_t)(uintptr_t)RXD; g[TXQ] = (uint32_t)(uintptr_t)TXD;
    g[MACL] = (uint32_t)MAC[3] << 24 | (uint32_t)MAC[2] << 16 | (uint32_t)MAC[1] << 8 | MAC[0]; g[MACH] = (uint32_t)MAC[5] << 8 | MAC[4];
    g[TXSR] = 0xFFFFFFFFu; g[RXSR] = 0xFFFFFFFFu;
    g[CTRL] = (p ? 0 : 0x10) | 0x0C;
    port_up = p;
}
static void link_check(void) {                           // use whichever port has a gigabit link
    int found = -1; uint32_t mbps = 0;
    for (int p = 0; p < 2; ++p) {
        const uint32_t s = mdio((uint32_t)p + 1, 17, 0, 0);
        if (s == 0xFFFF || (s & 0x0C00) != 0x0C00) continue;                   // link up and speed resolved
        const uint32_t v = (s >> 14) == 2 ? 1000 : (s >> 14) == 1 ? 100 : 10;
        if (v > mbps) mbps = v;
        if (v == 1000 && (s & 0x2000) && (found < 0 || p == port_up)) found = p;
    }
    if (found >= 0 && found != port_up) gem_start(found);
    if (found < 0 && port_up >= 0) { GEM(port_up)[CTRL] = port_up ? 0 : 0x10; port_up = -1; }
    if (port_up >= 0) S->net_errors += GEM(port_up)[0x190 / 4] + GEM(port_up)[0x1A0 / 4] + GEM(port_up)[0x1A4 / 4];   // bad FCS, no buffer, overrun
    S->net_mbps = mbps; S->net_port = found < 0 ? 0 : (uint32_t)found + 1;
}

static void tx_kick(void) { barrier(); GEM(port_up)[CTRL] |= 0x200; }
static uint8_t *tx_buffer(void) {                        // next free frame, or null if the link stopped
    const uint64_t end = ticks() + 2000000;              // 20 ms
    while (!(TXD[4 * tx_at + 1] & TX_USED)) {
        if (!(GEM(port_up)[TXSR] & 8)) tx_kick();
        if (ticks() > end) { S->net_errors++; gem_start(port_up); return 0; }
    }
    return TXBUF(tx_at);
}
static void tx_send(uint32_t head, const volatile void *body, uint32_t bytes) {
    volatile uint32_t *d = TXD + 4 * tx_at;
    if (!bytes) { body = TXBUF(tx_at) + 14; bytes = head - 14; head = 14; }    // always two descriptors
    d[2] = (uint32_t)(uintptr_t)body; d[3] = bytes | TX_LAST | (tx_at == TXN - 1 ? TX_WRAP : 0);
    d[0] = (uint32_t)(uintptr_t)TXBUF(tx_at);
    barrier();
    d[1] = head;                                         // hands the frame to the controller
    tx_kick();
    tx_at = (tx_at + 1) % TXN; S->net_tx++;
}
static uint32_t sum16(const uint8_t *p, uint32_t n) {
    uint32_t s = 0;
    for (uint32_t i = 0; i + 1 < n; i += 2) s += get16(p + i);
    if (n & 1) s += (uint32_t)p[n - 1] << 8;
    while (s >> 16) s = (s & 0xFFFF) + (s >> 16);
    return ~s & 0xFFFF;
}
static void ip_header(uint8_t *f, const peer_t *to, uint32_t proto, uint32_t bytes) {
    static uint16_t serial;
    memcpy(f, to->mac, 6); memcpy(f + 6, MAC, 6); put16(f + 12, 0x0800);
    uint8_t *h = f + 14;
    put16(h, 0x4500); put16(h + 2, 20 + bytes); put16(h + 4, serial++); put16(h + 6, 0x4000);
    h[8] = 64; h[9] = (uint8_t)proto; put16(h + 10, 0); put32(h + 12, NET_IP); put32(h + 16, to->ip);
    put16(h + 10, sum16(h, 20));
}
// Reply: 16-byte header, then either a copy of a small block or a pointer into DDR4 that the controller reads itself.
static void reply(const peer_t *to, uint32_t op, uint32_t id, uint32_t addr, const volatile void *body, uint32_t bytes, int copy) {
    uint8_t *f = tx_buffer();
    if (!f) return;
    ip_header(f, to, 17, 24 + bytes);
    put16(f + 34, NET_PORT); put16(f + 36, to->port); put16(f + 38, 24 + bytes); put16(f + 40, 0);   // no UDP checksum; the Ethernet FCS covers it
    const uint32_t h[4] = {NET_MAGIC, op | OP_REPLY, id, addr};
    memcpy(f + 42, h, 16);
    if (copy && bytes) memcpy(f + 58, (const void *)(uintptr_t)body, bytes);
    if (copy) tx_send(58 + bytes, 0, 0); else tx_send(58, body, bytes);
}
// Sends as much as the transmit ring takes, so that other requests are still answered meanwhile.
static void stream_poll(void) {
    for (uint32_t k = 0; k < 8; ++k, stream_at = (stream_at + 1) % 8)
        while (stream[stream_at].left) {
            if (!(TXD[4 * tx_at + 1] & TX_USED)) return;
            const uint32_t a = stream[stream_at].addr, bytes = stream[stream_at].left < CHUNK ? stream[stream_at].left : CHUNK;
            reply(&stream[stream_at].peer, OP_READ, stream[stream_at].id, a, (const volatile void *)(uintptr_t)a, bytes, 0);
            stream[stream_at].addr += bytes; stream[stream_at].left -= bytes;
        }
}
static void stream_add(const peer_t *to, uint32_t id, uint32_t addr, uint32_t bytes) {     // when all are in use the host asks again
    for (uint32_t k = 0; k < 8; ++k) if (!stream[k].left) { stream[k].peer = *to; stream[k].id = id; stream[k].addr = addr; stream[k].left = bytes; return; }
}
static int within(uint32_t a, uint32_t bytes, uint32_t base, uint32_t size) { return a >= base && bytes <= size && a - base <= size - bytes && !((a | bytes) & 3) && bytes; }
static int board_busy(void) { return S->done != S->seq; }
static void send_done(void) { reply(&job.peer, OP_RUN, job.id, 0, S, sizeof(shared_t), 1); }

static void on_udp(const peer_t *from, const uint8_t *p, uint32_t bytes) {
    uint32_t h[4];
    if (bytes < 16) return;
    memcpy(h, p, 16); p += 16; bytes -= 16;
    if (h[0] != NET_MAGIC) return;
    const uint32_t op = h[1], id = h[2], addr = h[3];
    if (op == OP_STATE) reply(from, op, id, 0, S, sizeof(shared_t), 1);
    else if (op == OP_WRITE) {                           // dropped while a command runs; the PC retries
        if (board_busy() || !(within(addr, bytes, HOST_SRC, SRC_BANK) || within(addr, bytes, MAP_MEM, MAP_BYTES))) return;
        memcpy((void *)(uintptr_t)addr, p, bytes);
        reply(from, op, id, addr, 0, 0, 1);
    } else if (op == OP_READ && bytes == 4) {
        uint32_t want; memcpy(&want, p, 4);
        if (within(addr, want, CAM_MEM, BANKS * BANK) || within(addr, want, OUT_MEM, BANKS * BANK) || within(addr, want, SRC_MEM, BANKS * SRC_BANK)) stream_add(from, id, addr, want);
    } else if (op == OP_RUN && bytes == 28) {
        const int same = job.known && job.peer.ip == from->ip && job.peer.port == from->port;
        if (same && (int32_t)(id - job.id) <= 0) { if (id == job.id && !job.waiting) send_done(); return; }   // a repeat never runs twice
        if (board_busy() || job.waiting) return;
        uint32_t a[7]; memcpy(a, p, 28);
        S->cmd = a[0]; S->w = a[1]; S->h = a[2]; S->p1 = a[3]; S->p2 = a[4]; S->unique = a[5]; S->camera = a[6];
        job.peer = *from; job.id = id; job.seq = S->seq + 1; job.known = job.waiting = 1;
        barrier();
        S->seq = job.seq;
    }
}
static void on_frame(uint8_t *f, uint32_t n) {
    if (n >= 42 && get16(f + 12) == 0x0806) {            // ARP: who has our address?
        if (get32(f + 14) != 0x00010800 || get32(f + 18) != 0x06040001 || get32(f + 38) != NET_IP) return;
        uint8_t *o = tx_buffer(); if (!o) return;
        memset(o, 0, 60); memcpy(o, f + 22, 6); memcpy(o + 6, MAC, 6); put16(o + 12, 0x0806);
        put32(o + 14, 0x00010800); put32(o + 18, 0x06040002); memcpy(o + 22, MAC, 6); put32(o + 28, NET_IP); memcpy(o + 32, f + 22, 10);
        tx_send(60, 0, 0); return;
    }
    if (n < 42 || get16(f + 12) != 0x0800 || f[14] != 0x45 || (get16(f + 20) & 0x3FFF) || get32(f + 30) != NET_IP) return;   // plain IPv4, not fragmented
    const uint32_t total = get16(f + 16);
    if (total < 28 || total > n - 14) return;
    peer_t from; memcpy(from.mac, f + 6, 6); from.ip = get32(f + 26); from.port = get16(f + 34);
    if (f[23] == 1 && f[34] == 8) {                      // ping
        uint8_t *o = tx_buffer(); if (!o) return;
        const uint32_t icmp = total - 20;
        f[34] = 0; put16(f + 36, 0); put16(f + 36, sum16(f + 34, icmp));
        ip_header(o, &from, 1, icmp); memcpy(o + 34, f + 34, icmp); tx_send(34 + icmp, 0, 0);
    } else if (f[23] == 17 && get16(f + 36) == NET_PORT && get16(f + 38) >= 8 && get16(f + 38) <= total - 20) on_udp(&from, f + 42, get16(f + 38) - 8u);
}

static void net_poll(void) {
    static uint64_t next;
    static uint8_t frame[FRAME] __attribute__((aligned(64)));
    if (ticks() > next) { link_check(); next = ticks() + 50000000; }           // twice a second
    if (port_up < 0) return;
    for (int k = 0; k < 64 && (RXD[2 * rx_at] & 1); ++k) {
        barrier();
        const uint32_t s = RXD[2 * rx_at + 1], n = s & 0x1FFF;
        const int whole = (s & 0xC000) == 0xC000 && n <= FRAME;
        if (whole) memcpy(frame, RXBUF(rx_at), n);
        RXD[2 * rx_at + 1] = 0; barrier();
        RXD[2 * rx_at] = (uint32_t)(uintptr_t)RXBUF(rx_at) | (rx_at == RXN - 1 ? 2 : 0);
        rx_at = (rx_at + 1) % RXN; S->net_rx++;
        if (whole) on_frame(frame, n);
        if (port_up < 0) return;
    }
    if (job.waiting && S->done == job.seq) { barrier(); job.waiting = 0; send_done(); }
    stream_poll();
    const uint32_t last = (tx_at + TXN - 1) % TXN;       // restart a transmitter that stopped with work queued
    if (!(TXD[4 * last + 1] & TX_USED) && !(GEM(port_up)[TXSR] & 8)) tx_kick();
}
