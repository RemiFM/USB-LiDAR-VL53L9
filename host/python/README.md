# Python host library

Reads the board from Python: verified packets, IMU samples, and LiDAR frames turned
into 3D points with the sensor's own calibration. Works live over USB or on recordings
made with the web app (`session-*.bin`), on Linux, macOS and Windows, with no native build.

Depth uses the web app's WebAssembly build of ST's processing library
(`application/src/processing/wasm/vl53l9.wasm`), run here with
[wasmtime](https://github.com/bytecodealliance/wasmtime-py). For the same input it gives
the same numbers as the browser (tested).

## Install

From a clone of this repository (the package finds the `.wasm` file in it):

```bash
cd host/python
pip install -e .          # pyserial, numpy, wasmtime
```

## Use

```python
from usb_lidar import PKT_IMU, PKT_LIDAR_CALIB, PKT_LIDAR_FRAME, decode_imu, decode_lidar_frame
from usb_lidar.device import Device
from usb_lidar.lidar import LidarProcessor

with Device() as dev:                  # first board found by USB ID cafe:4010
    dev.start()                        # info + calibration, IMU and LiDAR streams on
    proc = None
    for p in dev.packets():
        if p.type == PKT_LIDAR_CALIB:
            proc = LidarProcessor(p.payload)
        elif p.type == PKT_LIDAR_FRAME and proc:
            f = proc.process(decode_lidar_frame(p))
            print(f.frame, f.t_us, f.points().shape)   # (N, 3) mm
        elif p.type == PKT_IMU:
            s = decode_imu(p)                          # s.accel_mg, s.gyro_mdps, s.t_us
```

Replay a recording with `usb_lidar.read_session('session-….bin')` instead of `dev.packets()`.
`examples/to_ply.py` saves frames as PLY point clouds, live or from a recording.

`LidarFrame` holds 42×54 arrays: `xyz` (mm), `depth`, `reflectance`, `confidence` and
`status` (0 = valid). Invalid zones are NaN. Coordinates are in ST's camera frame
(x right, y down, z along the optical axis), not in the web app's board frame
(`application/src/processing/mounting.ts`). Timestamps are the MCU's microseconds since boot,
the same clock for IMU and LiDAR packets.

## Tests

```bash
python -m unittest discover -s tests
```

The protocol tests use the golden vectors in `firmware/tools/testdata`. The LiDAR tests run
synthetic frames through the wasm and compare the result with the same wasm called from Node
the way the web app calls it. They need `node`; without it that test is skipped. No real sensor frame
is included, so the depth values themselves are not checked against a reference.

## License

This package is MIT like the rest of the project. ST's processing library, which it loads,
is under ST's SLA0111: use it with ST sensors only (see `application/README.md`).
