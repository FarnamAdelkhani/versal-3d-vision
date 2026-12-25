// Stereo depth kernel: rectification, census matching over 128 disparities, four-path semi-global smoothing.
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdint.h>
#include <ap_int.h>

constexpr int kMaxW = 1280, kMaxH = 720;   // widths are multiples of 16
constexpr int kDisp = 128;                 // disparities tested at every pixel
constexpr int kGrid = 16;                  // lens map: one node every 16 pixels, linear in between
constexpr int kAhead = 63;                 // rectification may look this many rows up or down
#ifndef DEPTH_II
#define DEPTH_II 4                         // clocks per pixel in the matcher
#endif

typedef ap_uint<128> beat_t;
enum { DEPTH_OK = 0, DEPTH_BAD_SIZE = 1, DEPTH_BAD_ROWS = 2, DEPTH_BAD_PENALTY = 3 };

// src: h rows, each w bytes of the left image then w bytes of the right image.
// map: (h/16 rounded up, + 1) rows of (w/16 + 1) nodes, padded to an even count. A node is four int16: left dx, left dy, right dx,
//      right dy, the source position minus the rectified position in 1/64 pixel.
// out: for each row, w uint16 disparities in 1/16 pixel (0 means unknown), then w bytes of the rectified left image.
// Rows y0..y1-1 are matched and rows o0..o1-1 are written, so several kernels can share one frame.
extern "C" int depth_kernel(const beat_t *src, const beat_t *map, beat_t *out, int w, int h, int y0, int y1, int o0, int o1,
                            int p1, int p2, int unique);
