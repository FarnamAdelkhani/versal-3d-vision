# Versal 3D vision

Real-time stereo depth on an AMD Versal VMK180. A first-generation ZED camera plugs straight into the board. The FPGA turns its two views into a distance for every pixel, and a browser shows the result as a moving 3D scene.

**Status:** depth, camera and viewer run on the board. Object tracking, a safety zone and object detection are planned.

## Measured on the board

One VMK180, December 2026, one depth engine at 300 MHz.

| | |
|---|---|
| Picture | 1280 × 720, 128 disparities, 1/16 pixel steps |
| FPGA time per picture | 12.36 ms, enough for 81 pictures a second |
| Live rate | 4.6 pictures a second, limited by the board's USB 2.0 port |
| Correctness | Output identical to the C++ model, byte for byte, on the 720p test scene |
| Size with AMD's base design | 91,047 LUTs (10%), 64 DSP58 (3%), 36 block RAMs (4%), 59 UltraRAMs (13%) |
| Timing | Met at 300 MHz with 0.005 ns to spare |

On a drawn test scene with exactly known distances, the C++ model finds depth for 97% of the pixels both cameras can see, and 98.6% of those are within one pixel of the true shift.

## How it works

1. **Cortex-A72 #0** is the USB host. It collects the camera's packets into pictures and starts the FPGA.
2. **The FPGA** straightens both views, gives every pixel a 62-bit census signature, compares 128 shifts at once, smooths along four paths, checks left against right, and applies a 3 × 3 median.
3. **Cortex-A72 #1** sends the results over Ethernet.
4. **Cortex-R5F #0** stops a stalled run and blinks one LED per processor. **Cortex-R5F #1** finds the nearest object.

The programs are bare metal. Images are loaded over JTAG and disappear at power-off. Flash is never written.

## Run it

You need Vitis and Vivado 2026.2, Node.js 22 or newer, Python 3 with NumPy, and an Ethernet cable from the board to the PC.

```
cd hardware/scripts  # set DEPTH_FLOW=csynth,ip, then run hls.tcl with vitis-run --mode hls
vivado -mode batch -source hardware/board/build.tcl -tclargs <out> <kernel IP> <UG1305 edt_versal.tcl> 8 1 300
python hardware/board/software.py 1 300
xsdb hardware/board/load.tcl build/k1/depth.pdi
npm start            # http://localhost:8190
```

The output folder must be `build/k1`. The base design is AMD's `edt_versal.tcl` from the [UG1305 tutorial](https://github.com/Xilinx/Embedded-Design-Tutorials).

**Calibrate first.** Every camera is different. Open `/calibrate.html` on a flat screen and follow the hints. It needs OpenCV 4 in `build/venv` (`pip install "opencv-python-headless<5"`).

## Limits

- Nothing closer than about 0.7 m can be measured, and plain surfaces leave gaps.
- Unplugging the camera, or stopping its stream, needs a reload of the board.
- The Ethernet link has no login or encryption. Use a direct cable.
- Only the first-generation ZED over USB 2.0 has been tried.

## Tests

- `npm test` checks the lens correction.
- `build/venv/Scripts/python tests/calibrate_test.py` calibrates two simulated cameras.
- `node hardware/board/validate.js` checks a real board against the C++ model.

## License

Apache-2.0. Not affiliated with AMD or Stereolabs.
