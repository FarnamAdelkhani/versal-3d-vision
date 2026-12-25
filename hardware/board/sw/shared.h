// Memory shared by the host and the four processors, in DDR4 that no core caches.
// Offsets are part of the host protocol (scripts/board.js). SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stddef.h>
#include <stdint.h>

#define SHARED_BASE 0x40000000u
#define USB_MEM     0x43000000u     // controller structures, 4 MB
#define MAP_MEM     0x44000000u     // lens map, written by the host
#define HOST_SRC    0x46000000u     // gray stereo picture from the host, w left bytes then w right bytes per row
#define SRC_MEM     0x48000000u     // the same from the camera, one per bank
#define CAM_MEM     0x49000000u     // camera picture with color (YUYV), one per bank
#define OUT_MEM     0x4B000000u     // kernel output, one per bank: depth, then rectified gray, for each row
#define USB_DATA    0x50000000u     // camera packets, 16 MB
#define BANK        0x800000u
#define SRC_BANK    0x200000u
#define BANKS       3u
#define MAP_BYTES   0x8000u
#define MAX_W       1280u
#define MAX_H       720u
#define MAGIC       0x48545044u     // "DPTH"

enum { CORE_A72_0, CORE_A72_1, CORE_R5_0, CORE_R5_1, CORES };
enum { CMD_SETTINGS = 1, CMD_DEPTH = 2 };       // DEPTH runs once on the host's picture
enum { ST_OK = 0, ST_BAD_INPUT = 1, ST_KERNEL_REJECTED = 2, ST_WATCHDOG = 3, ST_BAD_COMMAND = 5 };
enum { USB_OFF, USB_WAITING, USB_STARTING, USB_STREAMING, USB_FAILED };

typedef volatile struct {
    uint32_t alive, id, beat, fault;            // fault: 0, or 0x80000000 | exception class
    uint64_t fault_pc, fault_addr;
} core_t;                                       // 32 bytes

typedef volatile struct {
    // 0x000: written by the host. seq is written last.
    uint32_t seq, cmd, w, h, p1, p2, unique, camera;    // camera: 1 keeps it running
    uint32_t pad0[8];
    // 0x040: written by A72 #0
    uint32_t done, status, kernel_rc, kernel_calls;
    uint32_t tick_hz, mhz, kernels, busy;
    uint32_t kernel_ticks, copy_ticks, frame_w, frame_h;    // for the latest frame
    uint32_t frame, front, from_camera, frame_ticks;        // frame counts up last; frame_ticks: last packet to depth ready
    // 0x080: camera, written by A72 #0
    uint32_t usb_state, usb_portsc, usb_vid_pid, usb_step;  // step: how far starting got, and the controller's code << 8 if it failed
    uint32_t usb_frames, usb_short, usb_errors, usb_restarts;
    uint32_t cam_interval, cam_bytes, cam_payload, period_ticks;
    uint32_t pad1[4];
    // 0x0C0: written by R5F #0
    uint32_t trip, trips, longest_busy_cycles, led;
    // 0x0D0: written by R5F #1, from the latest depth picture
    uint32_t seen_frame, valid_permille, nearest_x16, nearest_xy;   // largest disparity with real support, and where
    uint32_t scan_cycles, pad2[7];
    // 0x100: written by A72 #1
    uint32_t net_mbps, net_port, net_rx, net_tx, net_errors;
    float celsius, hottest; uint32_t pad3;
    uint32_t pad4[8];
    core_t core[CORES];                         // 0x140
} shared_t;

#ifdef __cplusplus
#define SA static_assert
#else
#define SA _Static_assert
#endif
SA(offsetof(shared_t, done) == 0x40, "layout");
SA(offsetof(shared_t, usb_state) == 0x80, "layout");
SA(offsetof(shared_t, trip) == 0xC0, "layout");
SA(offsetof(shared_t, seen_frame) == 0xD0, "layout");
SA(offsetof(shared_t, net_mbps) == 0x100, "layout");
SA(offsetof(shared_t, core) == 0x140 && sizeof(shared_t) == 0x1C0, "layout");
#define S ((shared_t *)(uintptr_t)SHARED_BASE)
