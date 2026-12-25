# Versal 3D vision

**Point a stereo camera at the world and watch it turn into 3D, with every distance computed on an FPGA.**

![A room of colored balls and boxes, reconstructed as a cloud of 3D points and turned from side to side](docs/images/scene.webp)

A ZED stereo camera plugs straight into an AMD Versal VMK180. The FPGA compares the camera's two views and works out how far away every pixel is. A browser shows the result as a scene you can turn and zoom.

> Every picture on this page comes from a scene drawn by a computer, so that its true distances are known. The depth in them was computed by the FPGA on a real board.

| | Measured on one VMK180, December 2026 |
|---|---|
| **Time per picture on the FPGA** | 12.4 ms at 1280 × 720, enough for 81 pictures a second |
| **Work per picture** | 118 million pixel comparisons, 128 for every pixel |
| **Live rate** | 4.6 pictures a second, limited by the board's USB 2.0 port |
| **Chip used** | 10% of the logic, 3% of the DSP blocks |
| **Correctness** | Identical to the C++ model, byte for byte, on a 720p test picture |

**Works today:** camera, depth, calibration and the 3D viewer. **Planned:** tracking objects, a safety zone and recognizing what it sees.

## The viewer

![The viewer, with the 3D scene, the depth map, the straightened camera picture, and live readings from the board](docs/images/viewer.jpg)

Drag to turn, scroll to zoom, Shift + drag to move. The panel shows the depth map, the camera picture and live readings from the board. The white square marks the nearest object.

The black shadows are not errors. Those spots are hidden from one of the two lenses, so their distance cannot be known.

## How it sees depth

Your eyes see the world from two places. Hold up a finger and close one eye, then the other: the finger jumps, and the far wall barely moves. The FPGA measures that jump for every pixel.

$$\text{distance} = \frac{\text{focal length} \times \text{distance between the lenses}}{\text{shift in pixels}}$$

![Depth map in which red is near and blue is far](docs/images/depth-map.jpg)

```mermaid
flowchart TB
    Z[ZED camera] -- USB --> A0["Cortex-A72 #0: USB host"]
    A0 -- both views --> FPGA
    subgraph FPGA
      direction LR
      R[Straighten<br>both views] --> C[Census<br>signatures] --> M[Compare<br>128 shifts] --> L[Check left<br>against right] --> F[Median<br>filter]
    end
    FPGA -- depth --> A1["Cortex-A72 #1: Ethernet"] --> B[3D viewer in the browser]
    FPGA -- depth --> R1["Cortex-R5F #1: nearest object"]
    R0["Cortex-R5F #0: watchdog"] -. stops a stalled run .-> A0
```

All FPGA stages run at the same time, like stations on an assembly line, and a new pixel enters every four clocks at 300 MHz.

- **Census signatures.** Each pixel is described by 62 yes-or-no answers: is this neighbor darker than me? That still works when the two lenses see different brightness.
- **Smoothing along paths.** A single pixel is easy to mismatch. Nearby pixels usually lie on the same surface, so each one takes its neighbors' answers into account.
- **Left against right.** Both views must agree on a match, or the pixel is left empty. A gap is better than a wrong distance.

The processors run bare metal, with no operating system.

## Calibration

Every camera leaves the factory slightly different. The lenses bend straight lines, and the two halves never point in exactly the same direction. The FPGA looks for matches along level rows, so if one view sits a few pixels higher than the other, it searches in the wrong place.

**It makes all the difference.** The same picture, on the same FPGA:

| Without calibration: 18% of pixels get a depth, and it is noise | With calibration: 92% of pixels |
|---|---|
| ![Colored noise with no recognizable shapes](docs/images/uncalibrated.jpg) | ![A clean depth map with clear shapes](docs/images/calibrated.jpg) |

Here is why. This is the same spot seen by the left and right lens. Follow a white line from one view to the other:

| Before: the right view sits lower | After: both views line up |
|---|---|
| ![Two views of a yellow ball at different heights](docs/images/rows-before.jpg) | ![Two views of a yellow ball at the same height](docs/images/rows-after.jpg) |

### Calibrate your camera in two minutes

There is nothing to print or measure. Run the viewer and click **Calibrate camera**.

![The calibration page, a large checkerboard with the hint "Taken. Move to a new angle." below it](docs/images/calibration-page.png)

1. Open the page on a **flat** screen and click **Start full screen**.
2. Point the camera at the checkerboard from half a meter to a meter away. Both lenses must see all of it.
3. Hold still until it beeps, then move to a new angle.
4. After about 20 beeps it is done, and the board uses the result at once.

Good angles are varied ones. Tilt the camera, turn it, go closer and farther, and put the checkerboard near every edge of the view:

![Six views of a checkerboard, tilted and turned in different ways, with colored lines through the corners that were found](docs/images/calibration-views.jpg)

The colored lines run through the 54 corners found in each view. From how they shift and bend, the software works out the shape of each lens and how the two sit relative to each other.

### How good is it?

| | |
|---|---|
| Simulated cameras, compared with the truth | Focal length within 0.5 pixels, sizes typically within 0.4% |
| A real first-generation ZED | Rows agree to 0.34 pixels, the median of 89 points in one live picture |

The page reports its own error and rejects a poor result. Distances rely on the ZED's 120 mm between the lenses.

## Accuracy

On a gray version of the drawn room, the C++ model finds a depth for 97% of the pixels that both lenses can see. Of those, 98.6% are within one pixel of the true shift, and the typical error is 0.15 pixels.

Stereo gets less certain with distance. For an error of a quarter pixel:

| Distance | 1 m | 2 m | 3 m | 5 m |
|---|---:|---:|---:|---:|
| **Off by about** | 0.3 cm | 1.2 cm | 2.7 cm | 7.6 cm |

Distances against a tape measure have not been checked yet.

## Build and run

You need a VMK180, a first-generation ZED, an Ethernet cable from the board to the PC, Vivado and Vitis 2026.2, Node.js 22 or newer, and Python 3. The scripts have been used on Windows.

**1. Build the FPGA image.** Set the environment variable `DEPTH_FLOW` to `csynth,ip` first. Download `edt_versal.tcl` for the VMK180 from AMD's [UG1305 tutorial](https://github.com/Xilinx/Embedded-Design-Tutorials); the design starts from it.

```
vitis-run --mode hls --tcl hardware/scripts/hls.tcl
vivado -mode batch -source hardware/board/build.tcl -tclargs <repo>/build/k1 <repo>/build/hls/d300_ii4_ip/s1/impl/ip <path>/edt_versal.tcl 8 1 300
python hardware/board/software.py 1 300
```

Use full paths with forward slashes. The Vivado step took about 50 minutes here.

**2. Load the board.** Plug the camera into the board's USB port, then:

```
xsdb hardware/board/load.tcl build/k1/depth.pdi
```

This is temporary. Flash is never written, and a power cycle clears it.

**3. Start the viewer** and open http://localhost:8190.

```
python -m venv build/venv
build/venv/Scripts/python -m pip install "opencv-python-headless<5"
npm start
```

## Tests

| | |
|---|---|
| `npm test` | Lens correction against known geometry |
| `build/venv/Scripts/python tests/calibrate_test.py` | Calibrates two simulated cameras and compares them with the truth |
| `node hardware/board/validate.js` | Real board: exact match with the C++ model, timing, bad input, lost packets, camera. Its header says what to prepare |

The generated hardware also matched the model exactly in RTL simulation, on a 320 × 96 picture.

## Limits

- Nothing closer than about 0.7 m can be measured, and plain surfaces leave gaps.
- Unplugging the camera means loading the board again.
- Only a first-generation ZED on the board's USB 2.0 port is supported.
- The Ethernet link has no login or encryption. Use a direct cable.

## Privacy

Camera pictures go from the board to your PC and stay there. The server only answers your own computer. Calibration and other files made on your PC go into `build/`, which git ignores.

## License

[Apache-2.0](LICENSE). Not affiliated with AMD or Stereolabs.
