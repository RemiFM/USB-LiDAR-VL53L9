# USB-C LiDAR Node (VL53L9)

<a href="https://ponca.io"><picture><source media="(max-width: 600px)" srcset="doc/launch-narrow.webp" width="100%"><img src="doc/launch-wide.webp" alt="USB-LiDAR-VL53L9 launches in January 2027. Sign up at ponca.io to get an email when it goes live." width="59.9%"></picture></a><a href="https://www.nextpcb.com"><picture><source media="(max-width: 600px)" srcset="doc/nextpcb-narrow.webp" width="100%"><img src="doc/nextpcb-wide.webp" alt="NextPCB is the manufacturing partner, helping out on the next hardware build." width="39.9%"></picture></a>

> [!IMPORTANT]
> **v0.2 is in manufacturing.** It is the validation revision before scaling up production. The main changes are:
> - Alternative part selection, to minimize BOM cost
> - Board size reduced from 34 × 30 mm to 30 × 30 mm
> - JST GH expansion connector with trigger input, trigger output and UART
> - LiDAR sensor placed in the very center of the PCB
> - Better placement for LEDs, more central on the board
> - Minimal, 3D-printable enclosure

<a href="https://upstar.dev/r/RemiFM/USB-LiDAR-VL53L9"><picture><source media="(prefers-color-scheme: dark)" srcset="https://upstar.dev/badge/RemiFM/USB-LiDAR-VL53L9/rank-card-dark.svg"><img alt="Upstar" src="https://upstar.dev/badge/RemiFM/USB-LiDAR-VL53L9/rank-card.svg" width="250" height="55"></picture></a>
<a href="https://upstar.dev/r/RemiFM/USB-LiDAR-VL53L9"><picture><source media="(prefers-color-scheme: dark)" srcset="https://upstar.dev/badge/RemiFM/USB-LiDAR-VL53L9/day/cpp-dark.svg"><img alt="Upstar: #5 Riser Of The Day in C &amp; C++, December 1, 2026" src="https://upstar.dev/badge/RemiFM/USB-LiDAR-VL53L9/day/cpp.svg" width="250" height="55"></picture></a>
<a href="https://upstar.dev/r/RemiFM/USB-LiDAR-VL53L9"><picture><source media="(prefers-color-scheme: dark)" srcset="https://upstar.dev/badge/RemiFM/USB-LiDAR-VL53L9/spotted-card-dark.svg"><img alt="Upstar: Spotted early at 251 stars, November 2026, now 1k" src="https://upstar.dev/badge/RemiFM/USB-LiDAR-VL53L9/spotted-card.svg" width="250" height="55"></picture></a>

<p align="center">
  <img src="doc/exploded.webp" alt="Exploded render of the v0.2 PCB between the front and back of its enclosure" width="48%">
  <img src="doc/assembly.jpg" alt="Assembled USB-LiDAR-VL53L9 PCB" width="48%">
</p>

A compact and low-cost USB device with integrated LiDAR sensor and IMU. This hardware node packages STMicroelectronics' VL53L9 advanced direct Time-of-Flight (dToF) matrix LiDAR with a 6-axis IMU into a plug-and-play USB-C device. Designed for mobile robotics, micro-UAVs, and academic SLAM research. The hardware is designed in KiCad 10.

> [!NOTE]
> **Want a ready-to-use device?** Sign up at [ponca.io](https://ponca.io) to hear when it launches in January 2027, and star the repository to follow development.

## Demo

<p align="center">
  <img src="doc/application.gif" alt="Web application showing the live LiDAR point cloud, depth map and IMU orientation" width="90%">
</p>

The board comes with a browser app (Chrome/Edge, no installation besides Node.js for the dev server): live 3D point cloud, depth map and top view of the LiDAR, IMU graphs and 3D orientation of the board, stream statistics, and recording/playback of sessions. See [`application/README.md`](application/README.md).

## System Architecture
![Block diagram showing VL53L9 LiDAR and LSM6DSV IMU connected to an STM32C55xx MCU, which interfaces to the host over USB Full-Speed](doc/block_diagram.png)

| Feature | Detail | Datasheet |
|---|---|---|
| **LiDAR** | ST VL53L9CX dToF module with up to 54×42 (2.3 k) discrete ranging zones, 5 cm–8.8 m range, 55°×42° field of view | [link](https://www.st.com/resource/en/datasheet/vl53l9cx.pdf) |
| **IMU** | ST LSM6DSV16X 6-axis IMU (LSM6DSV and LSM6DSV16BX are footprint-compatible and also supported by the firmware) | [link](https://www.st.com/resource/en/datasheet/lsm6dsv16x.pdf) |
| **MCU** | ST STM32C552KEU6 (Cortex-M33, 144 MHz), USB Full-Speed device | [link](https://www.st.com/en/microcontrollers-microprocessors/stm32c5-series.html) |

### Expansion connector (J2, JST GH 6-pin)

Mating housing: JST GHR-06V-S. Signal directions are from the USB LiDAR device's point of view.

| Pin | Signal | Direction | Description |
|---|---|---|---|
| 1 | +5V | Power input | Alternative to USB power (diode-OR'ed with VBUS) |
| 2 | UART_TX | Output | 3.3 V logic. Connect to the RX of the host device |
| 3 | UART_RX | Input | 3.3 V logic. Connect to the TX of the host device |
| 4 | TRIGGER_OUT | Output | 3.3 V push-pull. Connect to the trigger input of the next device to synchronize |
| 5 | TRIGGER_IN | Input | 3.3 V. Must be driven push-pull (high and low): the input has a weak pull-down, so an open-drain source that only pulls to GND will not work |
| 6 | GND | Ground | 0 V |

All signal pins have ESD protection and a 330 Ω series resistor.

## Repository Contents

| Folder | Contents |
|---|---|
| [`pcb/`](pcb) | KiCad 10 project: schematics, PCB layout, symbol and footprint libraries, 3D models (`pcb/3d/`). |
| [`pcb/production/`](pcb/production) | Fabrication outputs: Gerbers, BOM, pick-and-place positions, netlist and an interactive assembly guide. |
| [`firmware/`](firmware) | STM32C552 firmware (STM32CubeMX2 / CMake project): USB protocol, LiDAR and IMU drivers. See [`firmware/README.md`](firmware/README.md). |
| [`firmware/app/`](firmware/app) | Application code: USB protocol, LiDAR streaming, IMU detection, TinyUSB setup. |
| [`firmware/vendor/`](firmware/vendor) | Third-party code: TinyUSB, ST VL53L9 driver, ST IMU drivers (git submodules), HAL patch. |
| [`firmware/tools/`](firmware/tools) | `stream_check.py`: command-line check of the USB stream (rates, CRC, saves frames). |
| [`application/`](application) | Web app (TypeScript, Vite, Three.js): LiDAR and IMU visualization, recording, playback. See [`application/README.md`](application/README.md). |
| [`application/wasm/`](application/wasm) | ST's LiDAR processing library and the build script compiling it to WebAssembly. |
| [`doc/`](doc) | Images and diagrams used in this README. |

## Getting Started

1. **Firmware**: clone with submodules (`git clone --recursive`), then build and flash with an ST-Link, see [`firmware/README.md`](firmware/README.md).
2. **Plug in** the board over USB-C. It enumerates as a USB serial device "USB LiDAR & IMU" (`cafe:4010`); the LED blinks.
3. **Web app**: `cd application && npm install && npm run dev`, open http://localhost:5173 in Chrome or Edge and click **Connect**, see [`application/README.md`](application/README.md).

## Data Format

The board is a USB CDC (virtual serial) device. Everything it sends is framed in compact binary packets, which keeps the LiDAR stream well within USB Full-Speed and costs the MCU almost nothing. The reference definition is [`firmware/app/protocol.h`](firmware/app/protocol.h).

| Offset | Size | Field |
|---|---|---|
| 0 | 2 | sync `0xA5 0x5A` |
| 2 | 1 | packet type |
| 3 | 1 | protocol version (1) |
| 4 | 4 | sequence number over all packets (a gap means a lost packet) |
| 8 | 8 | MCU timestamp, µs since boot |
| 16 | 4 | payload length *n* |
| 20 | *n* | payload |
| 20+*n* | 4 | CRC-32 (zlib) over header and payload |

All fields are little-endian.

| Packet | Rate | Payload |
|---|---|---|
| **LiDAR frame** | ~35 fps | Frame counter, 54×42, raw ST frame (14,842 bytes, ~520 kB/s) |
| **LiDAR calibration** | on request | The sensor's factory calibration (2,332 bytes), needed to turn raw frames into depth |
| **IMU sample** | 120 Hz | Acceleration (mg) and angular rate (mdps) on 3 axes, temperature (°C), as floats |
| **Status** | 1 Hz | Sensor states, frame/sample counters, dropped frames, errors |
| **Info / Log** | on connect / on events | Text: firmware version, sensors, serial number; messages |

Depth is computed on the host from the raw frames with ST's processing library and the sensor's own calibration. The web app does this in the browser (WebAssembly).

The host controls the board with single ASCII characters, so it can also be driven from a serial terminal. For example `L`/`l` turns the LiDAR stream on/off, `I`/`i` the IMU stream, `C` requests the calibration and `V` the device info.

| Measured performance (54×42 zones, I3C at 12 MHz) | |
|---|---|
| LiDAR frame rate | ~35 fps |
| IMU output data rate | 120 Hz |
| USB throughput | ~520 kB/s |

## Mechanical Specs

The v0.2 PCB measures 30 × 30 mm (v0.1: 34 × 30 mm) and has 4×M3 mounting holes on a 20 mm square pitch, fitting small drone frame stacks.

## Example Projects

Projects from users of the board:

| Laan Labs: live 3D scanning with an iPhone | Rau7han: dashboard validated on an Arduino UNO Q |
|---|---|
| [![Laan Labs demo: live 3D scan with the LiDAR node and an iPhone](doc/demo_laanlabs.png)](https://www.youtube.com/watch?v=47Pw5VhnqPw) | [![Rau7han's VL53L9 dashboard running on an Arduino UNO Q](doc/demo_rau7han.png)](https://github.com/Rau7han/VL53L9-UNO-Q-LiDAR/tree/main) |
| Laan Labs combined the board with an iPhone and ARKit for live 3D scanning: real-time meshing, colored point clouds and a scan of a whole apartment, with less than ~$50 of hardware. [Watch the video](https://www.youtube.com/watch?v=47Pw5VhnqPw). | Rau7han built firmware and a native dashboard for the sensor and validated the board with an Arduino UNO Q. The project is openly available: [Rau7han/VL53L9-UNO-Q-LiDAR](https://github.com/Rau7han/VL53L9-UNO-Q-LiDAR/tree/main). |

Built something with the board? Open an issue or pull request to have it added here.

## Acknowledgements

Special thanks to [Rau7han](https://github.com/Rau7han) for his support in this project. He was the first user of the board and validated it before I could: while I was still struggling with manual assembly, he already had a working app. His firmware served as the reference for the LiDAR bring-up in this repository.

## License

The hardware design and the project's own code are released under the [MIT License](LICENSE). Third-party components keep their own licenses:
- ST VL53L9 driver: BSD-3-Clause.
- ST IMU drivers: BSD-3-Clause.
- TinyUSB: MIT.
- ST's VL53L9 processing library (`application/wasm/vendor/`, compiled into the web app): ST SLA0111, for use with ST sensors only.

See the license files in the respective folders.
