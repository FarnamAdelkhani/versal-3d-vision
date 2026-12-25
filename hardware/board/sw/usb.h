// USB host for one camera on the VMK180's USB 2.0 port: xHCI controller, UVC video over a bulk endpoint.
// Written for a first-generation ZED, which offers 2560 x 720 at 4 frames a second here. Polled, no interrupts.
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <string.h>
#include "a72.h"

#define XHCI      0xFE200000ul
#define R32(a)    (*(volatile uint32_t *)(uintptr_t)(a))
#define PORTSC    R32(XHCI + 0x420)
#define USBCMD    R32(XHCI + 0x20)
#define USBSTS    R32(XHCI + 0x24)
#define U_DCBAA   (USB_MEM + 0x0000)
#define U_CMD     (USB_MEM + 0x1000)            // 64 entries
#define U_ERST    (USB_MEM + 0x3000)
#define U_INPUT   (USB_MEM + 0x4000)
#define U_DEVICE  (USB_MEM + 0x5000)
#define U_CTL     (USB_MEM + 0x6000)            // 256 entries
#define U_BUF     (USB_MEM + 0x7000)
#define U_SPARRAY (USB_MEM + 0x8000)
#define U_SPARE   (USB_MEM + 0x10000)
#define U_EVENT   (USB_MEM + 0x100000)          // 4096 entries
#define U_VIDEO   (USB_MEM + 0x200000)          // PACKETS entries and a link
#define PACKETS   512u
#define PACKET    32768u
#define EVENTS    4096u

typedef volatile struct { uint32_t d[4]; } trb_t;
static struct { uint32_t db, rt, ctx, slot, ev, ev_cycle, cmd, ctl, ctl_cycle, vid, vid_cycle; } u;
#define CTLN 255u

static void wait_ms(uint32_t ms) { const uint64_t end = ticks() + ms * 100000ull; while (ticks() < end) {} }
static void put_trb(uint32_t at, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    trb_t *t = (trb_t *)(uintptr_t)at;
    t->d[0] = a; t->d[1] = b; t->d[2] = c; barrier(); t->d[3] = d; barrier();
}
static int next_event(uint32_t e[4]) {                   // 1 when there was one
    trb_t *t = (trb_t *)(uintptr_t)(U_EVENT + 16 * u.ev);
    if ((t->d[3] & 1) != u.ev_cycle) return 0;
    barrier();
    for (int k = 0; k < 4; ++k) e[k] = t->d[k];
    if (++u.ev == EVENTS) { u.ev = 0; u.ev_cycle ^= 1; }
    R32(u.rt + 0x38) = (U_EVENT + 16 * u.ev) | 8; R32(u.rt + 0x3C) = 0;
    return 1;
}
static int wait_event(uint32_t type, uint32_t e[4], uint32_t ms) {     // completion code, or 0 on timeout
    const uint64_t end = ticks() + ms * 100000ull;
    while (ticks() < end) if (next_event(e) && (e[3] >> 10 & 63) == type) return (int)(e[2] >> 24);
    return 0;
}
static uint32_t last_code;                               // of the latest command or control transfer, for the host
static int command(uint32_t ptr, uint32_t d3, uint32_t e[4]) {         // fewer than 64 per start, so the ring never wraps
    put_trb(U_CMD + 16 * u.cmd++, ptr, 0, 0, d3 | 1);
    R32(u.db) = 0;
    last_code = (uint32_t)wait_event(33, e, 6000);         // addressing a device may take 5 s
    return last_code == 1;
}
static void ctl_trb(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    put_trb(U_CTL + 16 * u.ctl, a, b, c, d | u.ctl_cycle);
    if (++u.ctl == CTLN) { put_trb(U_CTL + 16 * CTLN, U_CTL, 0, 0, 6u << 10 | 2 | u.ctl_cycle); u.ctl = 0; u.ctl_cycle ^= 1; }
}
static int control(uint32_t kind, uint32_t req, uint32_t value, uint32_t index, uint32_t len) {     // data is in U_BUF
    uint32_t e[4]; const uint32_t in = kind >> 7;
    ctl_trb(kind | req << 8 | value << 16, index | len << 16, 8, (len ? (in ? 3u : 2u) : 0u) << 16 | 2u << 10 | 1u << 6);
    if (len) ctl_trb(U_BUF, 0, len, in << 16 | 3u << 10);
    ctl_trb(0, 0, 0, (len && in ? 0u : 1u) << 16 | 4u << 10 | 1u << 5);
    R32(u.db + 4 * u.slot) = 1;
    last_code = (uint32_t)wait_event(32, e, 2000);
    return last_code == 1 || last_code == 13;
}
static uint32_t buf32(uint32_t at) { uint32_t v = 0; for (int k = 3; k >= 0; --k) v = v << 8 | *(volatile uint8_t *)(uintptr_t)(U_BUF + at + k); return v; }
static void give_packet(void) {                          // hand the next buffer to the controller
    put_trb(U_VIDEO + 16 * u.vid, USB_DATA + PACKET * u.vid, 0, PACKET, 1u << 10 | 1u << 5 | 1u << 2 | u.vid_cycle);
    if (++u.vid == PACKETS) { put_trb(U_VIDEO + 16 * PACKETS, U_VIDEO, 0, 0, 6u << 10 | 2 | u.vid_cycle); u.vid = 0; u.vid_cycle ^= 1; }
}

static void usb_stop(void) {                             // also puts the whole block through reset, as at power-on
    static uint32_t phy;
    if (!phy) phy = R32(XHCI + 0xC200);                  // set by the boot loader for this board's transceiver
    USBCMD = 0; wait_ms(20);
    R32(0xFF5E0314ul) = 1; barrier(); wait_ms(2); R32(0xFF5E0314ul) = 0; barrier(); wait_ms(20);
    R32(XHCI + 0xC200) = phy; wait_ms(2);
    R32(XHCI + 0xC110) = (R32(XHCI + 0xC110) & ~0x3000u) | 0x1000u;    // host
    USBCMD = 2;
    const uint64_t end = ticks() + 50000000;
    while (((USBCMD & 2) || (USBSTS & 0x800)) && ticks() < end) {}
}
// The port's 5 V switch, through the OTG control register of the USB3320 transceiver.
static void port_power(int on) {
    R32(XHCI + 0xC280) = 1u << 25 | 1u << 22 | 0x0Au << 16 | (on ? 0x66u : 0x06u); wait_ms(2);
}
// Prepares the controller and switches the port on. The camera needs a few seconds before it appears.
static void usb_open(void) {
    usb_stop();
    port_power(0); wait_ms(700); port_power(1);          // a camera stopped mid-picture only recovers from a power cycle
    memset((void *)(uintptr_t)USB_MEM, 0, 0x9000);
    memset((void *)(uintptr_t)U_EVENT, 0, 16 * EVENTS);
    memset((void *)(uintptr_t)U_VIDEO, 0, 16 * (PACKETS + 1));
    memset(&u, 0, sizeof u);
    u.db = XHCI + R32(XHCI + 0x14); u.rt = XHCI + R32(XHCI + 0x18); u.ctx = R32(XHCI + 0x10) & 4 ? 64 : 32;
    u.ev_cycle = u.ctl_cycle = u.vid_cycle = 1;
    const uint32_t h2 = R32(XHCI + 8), spare = (h2 >> 21 & 31) << 5 | h2 >> 27;
    if (spare) R32(U_DCBAA) = U_SPARRAY;
    for (uint32_t i = 0; i < spare && i < 64; ++i) R32(U_SPARRAY + 8 * i) = U_SPARE + 4096 * i;
    R32(U_ERST) = U_EVENT; R32(U_ERST + 8) = EVENTS; barrier();
    R32(XHCI + 0x58) = 1;                                // one device
    R32(XHCI + 0x50) = U_DCBAA; R32(XHCI + 0x54) = 0;
    R32(XHCI + 0x38) = U_CMD | 1; R32(XHCI + 0x3C) = 0;
    R32(u.rt + 0x28) = 1; R32(u.rt + 0x38) = U_EVENT; R32(u.rt + 0x3C) = 0; R32(u.rt + 0x30) = U_ERST; R32(u.rt + 0x34) = 0;
    USBCMD = 1;
    PORTSC = 0x200;
}
static int usb_present(void) { return PORTSC & 1; }

// Enumerates the camera and starts 2560 x 720 video. S->usb_step tells how far it got.
static int usb_start(void) {
    uint32_t e[4];
#define STEP(n, ok) do { S->usb_step = n; if (!(ok)) { S->usb_step = n | last_code << 8; return 0; } } while (0)
    PORTSC = 0x210; wait_ms(100);                        // reset the port
    const uint32_t speed = PORTSC >> 10 & 15;
    STEP(1, (PORTSC & 3) == 3 && speed == 3);
    STEP(2, command(0, 9u << 10, e));
    u.slot = e[3] >> 24;
    R32(U_INPUT + 4) = 3;
    R32(U_INPUT + u.ctx) = 1u << 27 | speed << 20; R32(U_INPUT + u.ctx + 4) = 1u << 16;
    R32(U_INPUT + 2 * u.ctx + 4) = 64u << 16 | 4u << 3 | 3u << 1; R32(U_INPUT + 2 * u.ctx + 8) = U_CTL | 1; R32(U_INPUT + 2 * u.ctx + 16) = 8;
    R32(U_DCBAA + 8 * u.slot) = U_DEVICE; barrier();
    STEP(3, command(U_INPUT, u.slot << 24 | 11u << 10, e));
    STEP(4, control(0x80, 6, 0x0100, 0, 18));
    const uint32_t id = buf32(8);
    S->usb_vid_pid = id << 16 | id >> 16;
    STEP(5, id == 0xF5802B03u);                          // the first ZED on a USB 2.0 port
    STEP(6, control(0x00, 9, 1, 0, 0));
    R32(U_INPUT) = 0; R32(U_INPUT + 4) = 9;
    R32(U_INPUT + u.ctx) = 3u << 27 | speed << 20;
    R32(U_INPUT + 4 * u.ctx + 4) = 512u << 16 | 6u << 3 | 3u << 1; R32(U_INPUT + 4 * u.ctx + 8) = U_VIDEO | 1; R32(U_INPUT + 4 * u.ctx + 16) = PACKET; barrier();
    STEP(7, command(U_INPUT, u.slot << 24 | 12u << 10, e));
    for (uint32_t k = 0; k < 28; k += 4) R32(U_BUF + k) = 0;
    R32(U_BUF) = 0x01010001; R32(U_BUF + 4) = 2500000;   // format 1, frame 1, 4 a second
    STEP(8, control(0x21, 0x01, 0x0100, 1, 26));
    STEP(9, control(0xA1, 0x81, 0x0100, 1, 26));
    S->cam_interval = buf32(4); S->cam_bytes = buf32(18); S->cam_payload = buf32(22);
    STEP(10, S->cam_bytes == 2560u * 720 * 2 && S->cam_payload <= PACKET);
    STEP(11, control(0x21, 0x01, 0x0200, 1, 26));
    for (uint32_t k = 0; k < PACKETS - 1; ++k) give_packet();
    R32(u.db + 4 * u.slot) = 3;
    STEP(12, 1);
    return 1;
}
// One camera packet, if there is one: its address and size. Returns -1 when the camera is gone or in trouble.
static int usb_packet(const uint8_t **data, uint32_t *bytes) {
    uint32_t e[4];
    if (!next_event(e)) return usb_present() && !(USBSTS & 0x1005) ? 0 : -1;       // unplugged, halted or a controller error
    const uint32_t type = e[3] >> 10 & 63, code = e[2] >> 24;
    if (type != 32) return 0;
    if (code != 1 && code != 13) return -1;
    const uint32_t k = (e[0] - U_VIDEO) / 16;
    if (k >= PACKETS) return -1;
    *data = (const uint8_t *)(uintptr_t)(USB_DATA + PACKET * k); *bytes = PACKET - (e[2] & 0xFFFFFF);
    return 1;
}
static void usb_release(void) { give_packet(); R32(u.db + 4 * u.slot) = 3; }
