"""Compile the four processor programs and combine them with the FPGA image into depth.pdi.

Usage: python software.py <kernels> <kernel MHz> [AMD release directory]     SPDX-License-Identifier: Apache-2.0
"""
import pathlib
import subprocess
import sys

here = pathlib.Path(__file__).resolve().parent
root = here.parents[1]
kernels = int(sys.argv[1])
mhz = int(sys.argv[2])
amd = pathlib.Path(sys.argv[3] if len(sys.argv) > 3 else r"C:\AMD\2026.2")
out = root / f"build/k{kernels}"
src = here / "sw"
a72 = amd / "gnu/aarch64/nt/aarch64-none/bin/aarch64-none-elf-gcc.exe"
r5 = amd / "gnu/armr5/nt/gcc-arm-none-eabi/bin/armr5-none-eabi-gcc.exe"
common = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-nostartfiles", "-Wl,--build-id=none", "-Wl,--no-warn-rwx-segments"]

programs = [
    ("a72_0", "a72-0", a72, ["-O3", "-mcpu=cortex-a72", "-fno-math-errno", "-Wl,--defsym=LOAD_ADDRESS=0x00100000", "-T", "a72.ld", "boot_a72.S"]),
    ("a72_1", "a72-1", a72, ["-O3", "-mcpu=cortex-a72", "-fno-math-errno", "-Wl,--defsym=LOAD_ADDRESS=0x04000000", "-T", "a72.ld", "boot_a72.S"]),
    ("r5_0", "r5-0", r5, ["-O2", "-mcpu=cortex-r5", "-mfpu=vfpv3-d16", "-mfloat-abi=hard", "-T", "r5.ld", "boot_r5.S"]),
    ("r5_1", "r5-1", r5, ["-O2", "-mcpu=cortex-r5", "-mfpu=vfpv3-d16", "-mfloat-abi=hard", "-T", "r5.ld", "boot_r5.S"]),
]
out.mkdir(parents=True, exist_ok=True)
parts = []
for core, (name, target, gcc, flags) in enumerate(programs):
    elf = out / f"{name}.elf"
    subprocess.run([str(gcc), f"-DCORE={core}", f"-DKERNELS={kernels}u", f"-DKERNEL_MHZ={mhz}", *common, *flags, f"{name}.c", "-o", str(elf)], cwd=src, check=True)
    level = ", exception_level = el-3" if target.startswith("a72") else ""
    parts.append(f"    {{ core = {target}{level}, file = {elf.as_posix()} }}")
    print(f"{elf.name}: {elf.stat().st_size:,} bytes")
base = out / "hw.pdi"
if not base.exists():
    sys.exit("Programs compiled. Build the FPGA image to make depth.pdi.")
bif = out / "depth.bif"
bif.write_text("depth:\n{\n  image { { type = bootimage, file = " + base.as_posix() + " } }\n  image\n  {\n    name = default_subsys, id = 0x1c000000\n" + "\n".join(parts) + "\n  }\n}\n")
subprocess.run([str(amd / "Vitis/bin/bootgen.bat"), "-arch", "versal", "-image", str(bif), "-w", "-o", str(out / "depth.pdi")], check=True)
print(f"depth.pdi: {(out / 'depth.pdi').stat().st_size:,} bytes")
