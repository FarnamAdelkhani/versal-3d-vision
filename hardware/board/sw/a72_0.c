// Cortex-A72 core 0: camera, depth kernels and host commands. SPDX-License-Identifier: Apache-2.0
#include <arm_neon.h>
#include <string.h>
#include "a72.h"
#include "usb.h"

#define K(k, r) (*(volatile uint32_t *)(uintptr_t)(0xA7000000u + 0x10000u * (k) + (r)))     // kernel registers, from xdepth_kernel_hw.h
enum { AP = 0x00, RET = 0x10, SRC = 0x18, MAP = 0x24, OUT = 0x30, W = 0x3C, H = 0x44, Y0 = 0x4C, Y1 = 0x54, O0 = 0x5C, O1 = 0x64, P1 = 0x6C, P2 = 0x74, UNIQUE = 0x7C };
#define SCNTR ((volatile uint32_t *)0xFF140000ul)        // system counter control
static uint32_t p1 = 12, p2 = 64, unique = 6, camera = 1;

static void beat(void) { S->core[CORE_A72_0].beat++; }

// One frame over all kernels, each on its own strip. A strip starts 32 rows early so that its smoothing has settled.
static int run_depth(uint32_t src, uint32_t out, uint32_t w, uint32_t h) {
    for (uint32_t k = 0; k < KERNELS; ++k) if (!(K(k, AP) & 4)) return ST_WATCHDOG;       // still stuck from an earlier run
    const uint64_t t = ticks();
    S->busy++;                                           // odd while running
    barrier();
    for (uint32_t k = 0; k < KERNELS; ++k) {
        const uint32_t o0 = k * h / KERNELS / 8 * 8, o1 = k + 1 == KERNELS ? h : (k + 1) * h / KERNELS / 8 * 8;
        K(k, SRC) = src; K(k, SRC + 4) = 0; K(k, MAP) = MAP_MEM; K(k, MAP + 4) = 0; K(k, OUT) = out; K(k, OUT + 4) = 0;
        K(k, W) = w; K(k, H) = h; K(k, Y0) = o0 > 32 ? o0 - 32 : 0; K(k, Y1) = o1 + 8 < h ? o1 + 8 : h; K(k, O0) = o0; K(k, O1) = o1;
        K(k, P1) = p1; K(k, P2) = p2; K(k, UNIQUE) = unique;
        barrier();
        K(k, AP) = 1;
    }
    int rc = ST_OK; uint32_t code = 0;
    for (uint32_t k = 0; k < KERNELS; ++k) {
        while (!(K(k, AP) & 2)) if (S->trip) { rc = ST_WATCHDOG; break; }
        if (rc) break;
        code |= K(k, RET);
    }
    barrier();
    S->busy++;
    S->kernel_ticks = (uint32_t)(ticks() - t); S->kernel_rc = code; S->kernel_calls++;
    return rc ? rc : code ? ST_KERNEL_REJECTED : ST_OK;
}
static void publish(uint32_t bank, uint32_t w, uint32_t h, uint32_t from_camera, uint64_t since) {
    static uint64_t before;
    const uint64_t now = ticks();
    S->front = bank; S->frame_w = w; S->frame_h = h; S->from_camera = from_camera;
    S->frame_ticks = (uint32_t)(now - since); S->period_ticks = (uint32_t)(now - before); before = now;
    barrier();
    S->frame++;
    barrier();
}
static uint32_t free_bank(void) { return (S->front + 1) % BANKS; }

// Camera packets to pictures: the bytes stay as they are for color, and every other one is the brightness.
static struct { uint32_t bank, at, id, sync; uint64_t copy; } cam;
static void on_packet(const uint8_t *p, uint32_t n) {
    if (n < 2) return;
    const uint32_t head = p[0], flags = p[1];
    if (head < 2 || head > n) { S->usb_errors++; cam.sync = 0; return; }
    if (cam.id != (flags & 1)) {                         // a new picture
        if (cam.sync && cam.at) S->usb_short++;
        cam.id = flags & 1; cam.at = 0; cam.sync = 1; cam.bank = free_bank(); cam.copy = 0;
    }
    if (!cam.sync) return;
    if (flags & 0x40) { S->usb_errors++; cam.sync = 0; return; }
    const uint32_t bytes = n - head, all = S->cam_bytes;
    if (bytes > all - cam.at || (bytes & 1)) { S->usb_errors++; cam.sync = 0; return; }
    const uint64_t t = ticks();
    uint8_t *yuv = (uint8_t *)(uintptr_t)(CAM_MEM + BANK * cam.bank + cam.at), *y = (uint8_t *)(uintptr_t)(SRC_MEM + SRC_BANK * cam.bank + cam.at / 2);
    p += head;
    uint32_t i = 0;
    for (; i + 64 <= bytes; i += 64) {                   // plain loads and stores: this memory is not cached
        const uint8x16_t a = vld1q_u8(p + i), b = vld1q_u8(p + i + 16), c = vld1q_u8(p + i + 32), d = vld1q_u8(p + i + 48);
        vst1q_u8(yuv + i, a); vst1q_u8(yuv + i + 16, b); vst1q_u8(yuv + i + 32, c); vst1q_u8(yuv + i + 48, d);
        vst1q_u8(y + i / 2, vuzp1q_u8(a, b)); vst1q_u8(y + i / 2 + 16, vuzp1q_u8(c, d));
    }
    for (; i < bytes; i += 2) { yuv[i] = p[i]; yuv[i + 1] = p[i + 1]; y[i / 2] = p[i]; }
    cam.at += bytes; cam.copy += ticks() - t;
    if (cam.at == all) {
        const uint64_t since = ticks();
        S->usb_frames++; S->copy_ticks = (uint32_t)cam.copy; cam.sync = 0; cam.at = 0;
        barrier();
        if (run_depth(SRC_MEM + SRC_BANK * cam.bank, OUT_MEM + BANK * cam.bank, 1280, 720) == ST_OK) publish(cam.bank, 1280, 720, 1, since);
    }
}
static void camera_poll(void) {
    static uint64_t next;
    S->usb_portsc = PORTSC;
    switch (S->usb_state) {
    case USB_OFF: if (camera) { usb_open(); S->usb_state = USB_WAITING; next = ticks() + 200000000; } break;
    case USB_WAITING:
        if (!usb_present()) { next = ticks() + 200000000; break; }         // the camera needs 2 s after it appears
        if (ticks() < next) break;
        S->usb_state = USB_STARTING; memset(&cam, 0, sizeof cam); cam.id = 2;
        S->usb_state = usb_start() ? USB_STREAMING : USB_FAILED; next = ticks() + 200000000;
        break;
    case USB_STREAMING: {
        const uint8_t *p; uint32_t n; int r;
        for (int k = 0; k < 64 && (r = usb_packet(&p, &n)) != 0; ++k) {
            if (r < 0) { S->usb_errors++; S->usb_state = USB_FAILED; next = ticks() + 50000000; return; }
            if (camera) on_packet(p, n); else cam.sync = 0;             // switched off: keep the link and drop the pictures
            usb_release(); next = ticks() + 300000000;
        }
        if (ticks() > next) { S->usb_state = USB_FAILED; next = ticks() + 1000000; }      // silent for 3 s
        break; }
    default:
        if (ticks() > next) { usb_stop(); S->usb_restarts++; S->usb_state = USB_OFF; }
    }
}

static int settings(void) {
    if (S->p1 < 1 || S->p1 >= S->p2 || S->p2 > 127 || S->unique > 63 || S->camera > 1) return ST_BAD_INPUT;
    p1 = S->p1; p2 = S->p2; unique = S->unique; camera = S->camera;
    return ST_OK;
}
int main(void) {
    if (!(SCNTR[0] & 1)) SCNTR[0] = 1;
    memset((void *)(uintptr_t)SHARED_BASE, 0, sizeof(shared_t));   // DDR4 holds noise after power-up
    memset((void *)(uintptr_t)MAP_MEM, 0, MAP_BYTES);              // no correction until the host sends a map
    S->tick_hz = 100000000u; S->kernels = KERNELS; S->mhz = KERNEL_MHZ;
    S->core[CORE_A72_0].id = midr();
    barrier();
    S->core[CORE_A72_0].alive = MAGIC;                   // releases the other cores
    uint32_t seen = 0;
    for (uint32_t idle = 0;; ++idle) {
        if ((idle & 0x3FFF) == 0) beat();
        camera_poll();
        const uint32_t seq = S->seq;
        if (seq == seen) continue;
        seen = seq;
        barrier();
        int rc = ST_BAD_COMMAND;
        if (S->cmd == CMD_SETTINGS) rc = settings();
        else if (S->cmd == CMD_DEPTH && (rc = settings()) == ST_OK) {
            const uint32_t w = S->w, h = S->h, bank = free_bank(); const uint64_t since = ticks();
            cam.sync = 0;                                // a half-received camera picture may use the same bank
            if (w > MAX_W || h > MAX_H) rc = ST_BAD_INPUT;
            else if ((rc = run_depth(HOST_SRC, OUT_MEM + BANK * bank, w, h)) == ST_OK) publish(bank, w, h, 0, since);
        }
        S->status = (uint32_t)rc;
        barrier();
        S->done = seq;
    }
}
