// Runs the kernel on files. Usage: tb <dir> <w> <h> <strips> [expected or -] [p1 p2 unique]   Reads raw.bin and map.bin, writes out.bin.
// With `expected`, the result must match that file exactly. SPDX-License-Identifier: Apache-2.0
#include "../hls/depth.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static std::vector<beat_t> load(const std::string &path) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) { printf("cannot open %s\n", path.c_str()); exit(2); }
    std::vector<beat_t> v; uint64_t w[2] = {0, 0};
    while (fread(w, 1, 16, f)) { beat_t b; b.range(63, 0) = w[0]; b.range(127, 64) = w[1]; v.push_back(b); w[0] = w[1] = 0; }
    fclose(f); return v;
}
int main(int argc, char **argv) {
    if (argc < 5) return 2;
    const std::string dir = argv[1];
    const int w = atoi(argv[2]), h = atoi(argv[3]), strips = atoi(argv[4]);
    const int p1 = argc > 6 ? atoi(argv[6]) : 8, p2 = argc > 7 ? atoi(argv[7]) : 40, unique = argc > 8 ? atoi(argv[8]) : 6;
    std::vector<beat_t> src = load(dir + "/raw.bin"), map = load(dir + "/map.bin"), out(w * h * 3 / 16);
    map.resize(4096); src.resize(kMaxW * kMaxH / 8); std::vector<beat_t> all(kMaxW * kMaxH * 3 / 16);
    if (depth_kernel(src.data(), map.data(), all.data(), w + 1, h, 0, h, 0, h, 8, 40, 6) != DEPTH_BAD_SIZE) return 3;
    if (depth_kernel(src.data(), map.data(), all.data(), w, h, 0, h + 1, 0, h, 8, 40, 6) != DEPTH_BAD_ROWS) return 3;
    if (depth_kernel(src.data(), map.data(), all.data(), w, h, 0, h, 0, h, 40, 8, 6) != DEPTH_BAD_PENALTY) return 3;
    const auto t = std::chrono::steady_clock::now();
    for (int k = 0; k < strips; ++k) {
        const int o0 = k * h / strips / 8 * 8, o1 = (k + 1) * h / strips / 8 * 8, y0 = o0 > 32 ? o0 - 32 : 0, y1 = o1 + 8 < h ? o1 + 8 : h;
        const int rc = depth_kernel(src.data(), map.data(), all.data(), w, h, y0, y1, o0, o1, p1, p2, unique);
        if (rc) { printf("strip %d: code %d\n", k, rc); return 1; }
    }
    printf("%d x %d in %d strip(s): %.2f s on this PC\n", w, h, strips, std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count());
    std::vector<uint64_t> bytes;
    for (size_t i = 0; i < out.size(); ++i) { bytes.push_back(all[i].range(63, 0).to_uint64()); bytes.push_back(all[i].range(127, 64).to_uint64()); }
    if (argc > 5 && strcmp(argv[5], "-")) {
        const std::vector<beat_t> want = load(dir + "/" + argv[5]);
        for (size_t i = 0; i < out.size(); ++i) if (want[i] != all[i]) { printf("MISMATCH at beat %d\n", (int)i); return 1; }
        printf("MATCH\n"); return 0;
    }
    FILE *f = fopen((dir + "/out.bin").c_str(), "wb"); fwrite(bytes.data(), 8, bytes.size(), f); fclose(f);
    return 0;
}
