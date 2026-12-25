// See depth.hpp. Every stage below runs at the same time, joined by streams.
// SPDX-License-Identifier: Apache-2.0
#include "depth.hpp"
#include <hls_stream.h>

typedef uint8_t u8;
struct pair_t { u8 l, r; };
struct census_t { ap_uint<62> l, r; u8 gray; };
struct match_t { u8 d, right; ap_int<5> sub; bool sure; u8 gray; };      // `right` belongs 127 pixels further back
struct depth_px { uint16_t d; u8 gray; };
struct node_t { ap_int<16> v[4]; };
struct span_t { int w, h, y0, y1, o0, o1; };

static int clampi(int v, int lo, int hi) {
#pragma HLS INLINE
    return v < lo ? lo : v > hi ? hi : v;
}

// ---- 1. Memory to streams ----
static void fetch(const beat_t *src, const beat_t *map, hls::stream<beat_t> &rows, hls::stream<beat_t> &nodes, span_t s) {
#pragma HLS INLINE off
    const int beats = ((s.w / kGrid + 2) / 2) * ((s.h + kGrid - 1) / kGrid + 1);
MAP:
    for (int i = 0; i < beats; ++i) {
#pragma HLS PIPELINE II = 1
#pragma HLS LOOP_TRIPCOUNT min = 1886 max = 1886
        nodes.write(map[i]);
    }
    const int per = s.w / 8, first = clampi(s.y0 - kAhead, 0, s.h) * per, last = clampi(s.y1 + kAhead, 0, s.h) * per;
ROWS:
    for (int i = first; i < last; ++i) {
#pragma HLS PIPELINE II = 1
#pragma HLS LOOP_TRIPCOUNT min = 115200 max = 115200
        rows.write(src[i]);
    }
}

// ---- 2. Rectification: 128 source rows of each camera, bilinear ----
typedef beat_t bank_t[2][2][64 * kMaxW / 32 + 8];                        // [row parity][word parity]
static u8 pick(const beat_t w0, const beat_t w1, ap_uint<5> i) {         // byte i of two neighbouring words; bit 4 picks the word
#pragma HLS INLINE
    const beat_t w = i[4] ? w1 : w0;
    return u8(w >> (8 * (i & 15)));
}
static u8 sample(const bank_t bank, int sx, int sy, int y, int w, int h) {   // sx, sy in 1/32 pixel
#pragma HLS INLINE
    const int ix = sx >> 5, iy = sy >> 5;
    const ap_uint<6> fx = sx & 31, fy = sy & 31;
    const bool ok = ix >= 0 && ix < w - 1 && iy >= 0 && iy < h - 1 && iy >= y - kAhead && iy + 1 <= y + kAhead;
    const ap_uint<11> x = ok ? ix : 0;
    const ap_uint<10> r = ok ? iy : 0;
    const ap_uint<7> word = x >> 4;                                      // 16 pixels
    beat_t v[2][2];
#pragma HLS ARRAY_PARTITION variable = v complete dim = 0
    for (int a = 0; a < 2; ++a) for (int b = 0; b < 2; ++b) {
#pragma HLS UNROLL
        const ap_uint<10> row = (r + (r[0] != a));                       // the row of the pair with this parity
        const ap_uint<7> col = (word + (word[0] != b));
        v[a][b] = bank[a][b][int(row(6, 1)) * (kMaxW / 32) + int(col >> 1)];
    }
    const beat_t t0 = v[r[0]][word[0]], t1 = v[r[0]][!word[0]], b0 = v[!r[0]][word[0]], b1 = v[!r[0]][!word[0]];
    const ap_uint<5> o = x & 15, q = o + 1;
    const int top = pick(t0, t1, o) * (32 - fx) + pick(t0, t1, q) * fx, bot = pick(b0, b1, o) * (32 - fx) + pick(b0, b1, q) * fx;
    const int mix = (top * (32 - fy) + bot * fy + 512) >> 10;
    return ok ? u8(mix) : u8(0);
}
static void rectify(hls::stream<beat_t> &rows, hls::stream<beat_t> &nodes, hls::stream<pair_t> &out, span_t s) {
#pragma HLS INLINE off
    static node_t grid[(kMaxH / kGrid + 1) * (kMaxW / kGrid + 2)];
#pragma HLS AGGREGATE variable = grid
    static bank_t left, right;
#pragma HLS ARRAY_PARTITION variable = left dim = 1 complete
#pragma HLS ARRAY_PARTITION variable = left dim = 2 complete
#pragma HLS ARRAY_PARTITION variable = right dim = 1 complete
#pragma HLS ARRAY_PARTITION variable = right dim = 2 complete
#pragma HLS BIND_STORAGE variable = left type = ram_1p impl = uram latency = 3
#pragma HLS BIND_STORAGE variable = right type = ram_1p impl = uram latency = 3
    const int per = ((s.w / kGrid + 2) / 2) * 2, total = per * ((s.h + kGrid - 1) / kGrid + 1);
GRID:
    for (int i = 0; i < total; i += 2) {
#pragma HLS PIPELINE II = 2
#pragma HLS LOOP_TRIPCOUNT min = 1886 max = 1886
        const beat_t b = nodes.read();
        for (int k = 0; k < 2; ++k) {
            node_t n;
            for (int c = 0; c < 4; ++c) n.v[c] = ap_int<16>(b.range(64 * k + 16 * c + 15, 64 * k + 16 * c));
            grid[i + k] = n;
        }
    }
    int loaded = clampi(s.y0 - kAhead, 0, s.h);
    const int stop = clampi(s.y1 + kAhead, 0, s.h);
LINES:
    for (int y = s.y0; y < s.y1; ++y) {
#pragma HLS LOOP_TRIPCOUNT min = 720 max = 720
        const int want = clampi(y + kAhead + 1, 0, stop);
    LOAD:
        for (; loaded < want; ++loaded) {
#pragma HLS LOOP_TRIPCOUNT min = 1 max = 1
            for (int i = 0; i < s.w / 8; ++i) {
#pragma HLS PIPELINE II = 1
#pragma HLS LOOP_TRIPCOUNT min = 160 max = 160
                const beat_t b = rows.read();
                const bool other = i >= s.w / 16;
                const int c = other ? i - s.w / 16 : i, at = ((loaded >> 1) & 63) * (kMaxW / 32) + (c >> 1);
                if (other) right[loaded & 1][c & 1][at] = b; else left[loaded & 1][c & 1][at] = b;
            }
        }
        // The map along this row: nodes in 1/1024 pixel.
        ap_int<21> line[kMaxW / kGrid + 2][4];
#pragma HLS ARRAY_PARTITION variable = line dim = 2 complete
        const int g = y / kGrid, fy = y % kGrid;
        node_t up;
    NODES:
        for (int i = 0; i < 2 * per; ++i) {
#pragma HLS PIPELINE II = 1
#pragma HLS LOOP_TRIPCOUNT min = 164 max = 164
            const node_t n = grid[(g + (i & 1)) * per + (i >> 1)];
            if (i & 1) { for (int c = 0; c < 4; ++c) line[i >> 1][c] = up.v[c] * (kGrid - fy) + n.v[c] * fy; }
            else up = n;
        }
        ap_int<21> a[4], b[4];
#pragma HLS ARRAY_PARTITION variable = a complete
#pragma HLS ARRAY_PARTITION variable = b complete
        for (int c = 0; c < 4; ++c) {
#pragma HLS UNROLL
            a[c] = 0; b[c] = line[0][c];
        }
    PIXELS:
        for (int x = 0; x < s.w; ++x) {
#pragma HLS PIPELINE II = 1
#pragma HLS LOOP_TRIPCOUNT min = 1280 max = 1280
            const int fx = x % kGrid;
            int at[4];
            for (int c = 0; c < 4; ++c) {
#pragma HLS UNROLL
                if (fx == 0) { a[c] = b[c]; b[c] = line[x / kGrid + 1][c]; }
                const int v = a[c] * (kGrid - fx) + b[c] * fx;           // 1/16384 pixel
                at[c] = ((c & 1 ? y : x) << 5) + ((v + 256) >> 9);
            }
            pair_t p;
            p.l = sample(left, at[0], at[1], y, s.w, s.h);
            p.r = sample(right, at[2], at[3], y, s.w, s.h);
            out.write(p);
        }
    }
}

// ---- 3. Census: each pixel becomes 62 bits, "is this neighbour darker than me?", over a 9 x 7 window ----
static ap_uint<62> signature(const u8 win[7][9]) {
#pragma HLS INLINE
    ap_uint<62> v = 0;
    int k = 0;
    for (int i = 0; i < 7; ++i) for (int j = 0; j < 9; ++j) {
#pragma HLS UNROLL
        if (i == 3 && j == 4) continue;
        v[k++] = win[i][j] < win[3][4];
    }
    return v;
}
static void census(hls::stream<pair_t> &in, hls::stream<census_t> &out, int w, int rows) {
#pragma HLS INLINE off
    static ap_uint<96> lines[kMaxW + 4];                                 // six rows, two cameras
#pragma HLS BIND_STORAGE variable = lines type = ram_s2p impl = bram latency = 2
    u8 wl[7][9], wr[7][9];
#pragma HLS ARRAY_PARTITION variable = wl complete dim = 0
#pragma HLS ARRAY_PARTITION variable = wr complete dim = 0
    for (int y = 0; y < rows + 3; ++y) {
#pragma HLS LOOP_TRIPCOUNT min = 723 max = 723
        for (int x = 0; x < w + 4; ++x) {
#pragma HLS PIPELINE II = 1
#pragma HLS LOOP_TRIPCOUNT min = 1284 max = 1284
#pragma HLS DEPENDENCE variable = lines type = inter false
            pair_t p = {0, 0};
            if (y < rows && x < w) p = in.read();
            const ap_uint<96> h = lines[x];
            ap_uint<96> next;
            next(79, 0) = h(95, 16); next(87, 80) = p.l; next(95, 88) = p.r;
            lines[x] = next;
            for (int i = 0; i < 7; ++i) {
#pragma HLS UNROLL
                for (int j = 0; j < 8; ++j) {
#pragma HLS UNROLL
                    wl[i][j] = wl[i][j + 1]; wr[i][j] = wr[i][j + 1];
                }
                wl[i][8] = i == 6 ? p.l : u8(h(16 * (i % 6) + 7, 16 * (i % 6)));
                wr[i][8] = i == 6 ? p.r : u8(h(16 * (i % 6) + 15, 16 * (i % 6) + 8));
            }
            if (y >= 3 && x >= 4) {
                census_t c;
                c.l = signature(wl); c.r = signature(wr); c.gray = wl[3][4];
                out.write(c);
            }
        }
    }
}

// ---- 4. Matching ----
struct costs_t { u8 v[3][kDisp]; u8 low[3]; };                           // paths from the up-left, up and up-right

static ap_uint<6> differ(ap_uint<62> a, ap_uint<62> b) {
#pragma HLS INLINE
    const ap_uint<62> x = a ^ b;
#ifdef __SYNTHESIS__
    ap_uint<6> n = 0;
    for (int i = 0; i < 62; ++i) {
#pragma HLS UNROLL
        n += x[i];
    }
    return n;
#else
    return __builtin_popcountll(x.to_uint64());
#endif
}
static u8 lowest(const u8 in[kDisp]) {
#pragma HLS INLINE
    u8 t[kDisp];
#pragma HLS ARRAY_PARTITION variable = t complete
    for (int i = 0; i < kDisp; ++i) {
#pragma HLS UNROLL
        t[i] = in[i];
    }
    for (int s = 1; s <= 7; ++s) {
#pragma HLS UNROLL
        for (int i = 0; i < (kDisp >> s); ++i) {
#pragma HLS UNROLL
            t[i] = t[2 * i] < t[2 * i + 1] ? t[2 * i] : t[2 * i + 1];
        }
    }
    return t[0];
}
// One step along a path: stay at the same disparity, move by one for p1, or jump anywhere for p2.
static void advance(const u8 cost[kDisp], const u8 prev[kDisp], u8 low, bool fresh, u8 p1, u8 p2, u8 next[kDisp]) {
#pragma HLS INLINE
    const ap_uint<9> jump = ap_uint<9>(low) + p2;
    for (int d = 0; d < kDisp; ++d) {
#pragma HLS UNROLL
        const ap_uint<9> below = d ? ap_uint<9>(prev[d - 1] + p1) : ap_uint<9>(511), above = d < kDisp - 1 ? ap_uint<9>(prev[d + 1] + p1) : ap_uint<9>(511);
        const ap_uint<9> side = below < above ? below : above, base = prev[d] < jump ? ap_uint<9>(prev[d]) : jump;
        const ap_uint<9> best = side < base ? side : base;
        next[d] = fresh ? cost[d] : u8(cost[d] + (best - low));
    }
}
static void match(hls::stream<census_t> &in, hls::stream<match_t> &out, int w, int rows, u8 p1, u8 p2, ap_uint<6> unique) {
#pragma HLS INLINE off
    static costs_t line[kMaxW];
#pragma HLS AGGREGATE variable = line compact = bit
#pragma HLS BIND_STORAGE variable = line type = ram_s2p impl = uram latency = 3
    costs_t prv, cur, nxt;
#pragma HLS ARRAY_PARTITION variable = prv.v complete dim = 0
#pragma HLS ARRAY_PARTITION variable = cur.v complete dim = 0
#pragma HLS ARRAY_PARTITION variable = nxt.v complete dim = 0
    ap_uint<62> seen[kDisp];                                             // right image, most recent first
#pragma HLS ARRAY_PARTITION variable = seen complete
    u8 along[kDisp], along_low = 0;                                      // path from the left
#pragma HLS ARRAY_PARTITION variable = along complete
    ap_uint<10> rs[kDisp]; u8 rd[kDisp];                                 // best match so far of 128 right-image pixels
#pragma HLS ARRAY_PARTITION variable = rs complete
#pragma HLS ARRAY_PARTITION variable = rd complete
    const int total = rows * w + kDisp - 1;
    int x = 0, y = 0;
PIXELS:
    for (int t = 0; t < total; ++t) {
#pragma HLS PIPELINE II = DEPTH_II
#pragma HLS LOOP_TRIPCOUNT min = 921727 max = 921727
#pragma HLS DEPENDENCE variable = line type = inter false
        const bool live = y < rows;                                      // afterwards only the right image drains
        census_t c = {0, 0, 0};
        if (live) c = in.read();
        for (int d = kDisp - 1; d > 0; --d) {
#pragma HLS UNROLL
            seen[d] = seen[d - 1];
        }
        seen[0] = c.r;
        u8 cost[kDisp];
#pragma HLS ARRAY_PARTITION variable = cost complete
        for (int d = 0; d < kDisp; ++d) {
#pragma HLS UNROLL
            cost[d] = d <= x ? u8(differ(c.l, seen[d])) : u8(63);
        }

        const int ahead = x == w - 1 ? 0 : x + 1;
        prv = cur; cur = nxt; nxt = line[ahead];
        costs_t now;
#pragma HLS ARRAY_PARTITION variable = now.v complete dim = 0
        advance(cost, prv.v[0], prv.low[0], y == 0 || x == 0, p1, p2, now.v[0]);
        advance(cost, cur.v[1], cur.low[1], y == 0, p1, p2, now.v[1]);
        advance(cost, nxt.v[2], nxt.low[2], y == 0 || x == w - 1, p1, p2, now.v[2]);
        for (int k = 0; k < 3; ++k) {
#pragma HLS UNROLL
            now.low[k] = lowest(now.v[k]);
        }
        if (live) line[x] = now;
        u8 h[kDisp];
#pragma HLS ARRAY_PARTITION variable = h complete
        advance(cost, along, along_low, x == 0, p1, p2, h);
        along_low = lowest(h);
        ap_uint<10> sum[kDisp];
#pragma HLS ARRAY_PARTITION variable = sum complete
        for (int d = 0; d < kDisp; ++d) {
#pragma HLS UNROLL
            along[d] = h[d];
            sum[d] = (ap_uint<10>(now.v[0][d]) + now.v[1][d]) + (ap_uint<10>(now.v[2][d]) + h[d]);
        }

        // Best disparity for this left pixel.
        ap_uint<10> ts[kDisp]; u8 td[kDisp];
#pragma HLS ARRAY_PARTITION variable = ts complete
#pragma HLS ARRAY_PARTITION variable = td complete
        for (int d = 0; d < kDisp; ++d) {
#pragma HLS UNROLL
            ts[d] = sum[d]; td[d] = d;
        }
        for (int s = 1; s <= 7; ++s) {
#pragma HLS UNROLL
            for (int i = 0; i < (kDisp >> s); ++i) {
#pragma HLS UNROLL
                const bool second = ts[2 * i + 1] < ts[2 * i];
                ts[i] = second ? ts[2 * i + 1] : ts[2 * i]; td[i] = second ? td[2 * i + 1] : td[2 * i];
            }
        }
        const u8 best = td[0];
        const ap_uint<10> s0 = ts[0];
        const ap_uint<11> limit = s0 + ((ap_uint<16>(s0) * unique) >> 6);
        bool rival = false;                                              // another, distant disparity is nearly as good
        for (int d = 0; d < kDisp; ++d) {
#pragma HLS UNROLL
            rival |= sum[d] <= limit && (d + 1 < best || d > best + 1);
        }
        // A parabola through the neighbouring costs gives sixteenths of a pixel.
        const bool inner = best > 0 && best < kDisp - 1;
        const int lo = inner ? int(sum[best - 1]) : 0, hi = inner ? int(sum[best + 1]) : 0;
        const ap_uint<12> bend = inner ? lo + hi - 2 * int(s0) : 0;
        const bool minus = lo < hi;
        const ap_uint<14> num = (minus ? hi - lo : lo - hi) * 8 + (bend >> 1);
        const ap_uint<4> step = bend ? ap_uint<14>(num / bend) : ap_uint<14>(0);
        match_t m;
        m.d = best; m.sub = minus ? -int(step) : int(step);
        m.sure = inner && !rival && x >= best; m.gray = c.gray;

        // The same sums, read along the other diagonal, give each right pixel its best match.
        ap_uint<10> vs[kDisp]; u8 vd[kDisp];
#pragma HLS ARRAY_PARTITION variable = vs complete
#pragma HLS ARRAY_PARTITION variable = vd complete
        for (int d = 0; d < kDisp; ++d) {
#pragma HLS UNROLL
            const bool take = live && d <= x && (d == 0 || sum[d] < rs[d]);  // slots with d > x still finish the row above
            vs[d] = take ? sum[d] : rs[d]; vd[d] = take ? u8(d) : rd[d];
        }
        m.right = vd[kDisp - 1];
        for (int d = 1; d < kDisp; ++d) {
#pragma HLS UNROLL
            rs[d] = vs[d - 1]; rd[d] = vd[d - 1];
        }
        out.write(m);
        if (x == w - 1) { x = 0; ++y; } else ++x;
    }
}

// ---- 5. Keep a disparity only if the right image agrees ----
static void agree(hls::stream<match_t> &in, hls::stream<depth_px> &out, int w, int rows) {
#pragma HLS INLINE off
    match_t held[128];
    u8 right[256];
#pragma HLS AGGREGATE variable = held
#pragma HLS BIND_STORAGE variable = right type = ram_s2p impl = lutram
#pragma HLS BIND_STORAGE variable = held type = ram_s2p impl = lutram
    const int total = rows * w + kDisp - 1;
    int x = 0;
    for (int t = 0; t < total; ++t) {
#pragma HLS PIPELINE II = 2
#pragma HLS LOOP_TRIPCOUNT min = 921727 max = 921727
#pragma HLS DEPENDENCE variable = held type = inter false
#pragma HLS DEPENDENCE variable = right type = inter false
        const match_t m = in.read();
        const ap_uint<8> at = t - (kDisp - 1);                           // the pixel that is now complete in both images
        const match_t p = held[at & 127];
        held[t & 127] = m;
        if (t < kDisp - 1) continue;
        const ap_uint<8> partner = at - p.d;
        const u8 r = partner == at ? m.right : right[partner];
        right[at] = m.right;
        const int gap = int(r) - int(p.d);
        depth_px o;
        o.d = p.sure && x >= p.d && gap >= -1 && gap <= 1 ? uint16_t(p.d * 16 + p.sub) : uint16_t(0);
        o.gray = p.gray;
        out.write(o);
        x = x == w - 1 ? 0 : x + 1;
    }
}

// ---- 6. A 3 x 3 median removes single wrong pixels ----
static uint16_t median9(uint16_t v[9]) {
#pragma HLS INLINE
#pragma HLS ARRAY_PARTITION variable = v complete
    for (int r = 0; r < 9; ++r) {
#pragma HLS UNROLL
        for (int i = r & 1; i + 1 < 9; i += 2) {
#pragma HLS UNROLL
            const uint16_t a = v[i], b = v[i + 1];
            v[i] = a < b ? a : b; v[i + 1] = a < b ? b : a;
        }
    }
    return v[4];
}
static void smooth(hls::stream<depth_px> &in, hls::stream<depth_px> &out, int w, int rows) {
#pragma HLS INLINE off
    static ap_uint<48> lines[kMaxW + 1];
#pragma HLS BIND_STORAGE variable = lines type = ram_s2p impl = bram latency = 2
    depth_px win[3][3];
#pragma HLS ARRAY_PARTITION variable = win complete dim = 0
    for (int y = 0; y < rows + 1; ++y) {
#pragma HLS LOOP_TRIPCOUNT min = 721 max = 721
        for (int x = 0; x < w + 1; ++x) {
#pragma HLS PIPELINE II = 1
#pragma HLS LOOP_TRIPCOUNT min = 1281 max = 1281
#pragma HLS DEPENDENCE variable = lines type = inter false
            depth_px p = {0, 0};
            if (y < rows && x < w) p = in.read();
            const ap_uint<48> h = lines[x];
            ap_uint<48> next;
            next(23, 0) = h(47, 24); next(39, 24) = p.d; next(47, 40) = p.gray;
            lines[x] = next;
            for (int i = 0; i < 3; ++i) {
#pragma HLS UNROLL
                win[i][0] = win[i][1]; win[i][1] = win[i][2];
            }
            win[0][2].d = h(15, 0); win[0][2].gray = h(23, 16);
            win[1][2].d = h(39, 24); win[1][2].gray = h(47, 40);
            win[2][2] = p;
            if (y >= 1 && x >= 1) {
                uint16_t v[9];
#pragma HLS ARRAY_PARTITION variable = v complete
                for (int i = 0; i < 9; ++i) {
#pragma HLS UNROLL
                    v[i] = win[i / 3][i % 3].d;
                }
                depth_px o = win[1][1];
                const bool edge = y == 1 || y == rows || x == 1 || x == w;
                if (o.d && !edge) o.d = median9(v);
                out.write(o);
            }
        }
    }
}

// ---- 7. Streams to memory ----
static void pack(hls::stream<depth_px> &in, hls::stream<beat_t> &out, span_t s) {
#pragma HLS INLINE off
    static beat_t gray[kMaxW / 16];
    for (int y = s.y0; y < s.y1; ++y) {
#pragma HLS LOOP_TRIPCOUNT min = 720 max = 720
        const bool keep = y >= s.o0 && y < s.o1;
        beat_t d = 0, g = 0;
        for (int x = 0; x < s.w; ++x) {
#pragma HLS PIPELINE II = 1
#pragma HLS LOOP_TRIPCOUNT min = 1280 max = 1280
            const depth_px p = in.read();
            d = (ap_uint<16>(p.d), d(127, 16)); g = (ap_uint<8>(p.gray), g(127, 8));
            if (x % 8 == 7 && keep) out.write(d);
            if (x % 16 == 15) gray[x / 16] = g;
        }
        for (int i = 0; i < s.w / 16 && keep; ++i) {
#pragma HLS PIPELINE II = 1
#pragma HLS LOOP_TRIPCOUNT min = 80 max = 80
            out.write(gray[i]);
        }
    }
}
static void store(hls::stream<beat_t> &in, beat_t *out, span_t s) {
#pragma HLS INLINE off
    const int per = s.w * 3 / 16;
    for (int i = s.o0 * per; i < s.o1 * per; ++i) {
#pragma HLS PIPELINE II = 1
#pragma HLS LOOP_TRIPCOUNT min = 172800 max = 172800
        out[i] = in.read();
    }
}

static void pipeline(const beat_t *src, const beat_t *map, beat_t *out, span_t s, int rows, u8 p1, u8 p2, ap_uint<6> unique) {
#pragma HLS INLINE off
#pragma HLS DATAFLOW
    hls::stream<beat_t> raw("raw"), nodes("nodes"), packed("packed");
    hls::stream<pair_t> flat("flat");
    hls::stream<census_t> signs("signs");
    hls::stream<match_t> matches("matches");
    hls::stream<depth_px> checked("checked"), smoothed("smoothed");
#pragma HLS STREAM variable = raw depth = 512
#pragma HLS STREAM variable = nodes depth = 32
#pragma HLS STREAM variable = flat depth = 2048
#pragma HLS STREAM variable = signs depth = 512
#pragma HLS STREAM variable = matches depth = 32
#pragma HLS STREAM variable = checked depth = 32
#pragma HLS STREAM variable = smoothed depth = 1024
#pragma HLS STREAM variable = packed depth = 512
#pragma HLS BIND_STORAGE variable = raw type = fifo impl = bram
#pragma HLS BIND_STORAGE variable = flat type = fifo impl = bram
#pragma HLS BIND_STORAGE variable = packed type = fifo impl = bram
    fetch(src, map, raw, nodes, s);
    rectify(raw, nodes, flat, s);
    census(flat, signs, s.w, rows);
    match(signs, matches, s.w, rows, p1, p2, unique);
    agree(matches, checked, s.w, rows);
    smooth(checked, smoothed, s.w, rows);
    pack(smoothed, packed, s);
    store(packed, out, s);
}

extern "C" int depth_kernel(const beat_t *src, const beat_t *map, beat_t *out, int w, int h, int y0, int y1, int o0, int o1,
                            int p1, int p2, int unique) {
#pragma HLS INTERFACE m_axi port = src bundle = gmem0 offset = slave depth = 115200 max_read_burst_length = 256 num_read_outstanding = 8 num_write_outstanding = 1 latency = 100
#pragma HLS INTERFACE m_axi port = map bundle = gmem0 offset = slave depth = 1886
#pragma HLS INTERFACE m_axi port = out bundle = gmem1 offset = slave depth = 172800 max_write_burst_length = 256 num_write_outstanding = 8 num_read_outstanding = 1 latency = 60
#pragma HLS INTERFACE s_axilite port = w
#pragma HLS INTERFACE s_axilite port = h
#pragma HLS INTERFACE s_axilite port = y0
#pragma HLS INTERFACE s_axilite port = y1
#pragma HLS INTERFACE s_axilite port = o0
#pragma HLS INTERFACE s_axilite port = o1
#pragma HLS INTERFACE s_axilite port = p1
#pragma HLS INTERFACE s_axilite port = p2
#pragma HLS INTERFACE s_axilite port = unique
#pragma HLS INTERFACE s_axilite port = return
    if (w < 256 || w > kMaxW || w % 16 || h < 32 || h > kMaxH || h % 8) return DEPTH_BAD_SIZE;
    if (y0 < 0 || y0 >= y1 || y1 > h || o0 < y0 || o0 >= o1 || o1 > y1 || y1 - y0 < 16) return DEPTH_BAD_ROWS;
    if (p1 < 1 || p1 >= p2 || p2 > 127 || unique < 0 || unique > 63) return DEPTH_BAD_PENALTY;
    const span_t s = {w, h, y0, y1, o0, o1};
    pipeline(src, map, out, s, y1 - y0, u8(p1), u8(p2), ap_uint<6>(unique));
    return DEPTH_OK;
}
