# CNC Grinder v2 — PC Software Prototype

This project is named **CNC Grinder v2** and implements the current PC-software milestone from Kaan's **BILEMAK — Machine Data and Next Steps for the PC Software** document (22 Nov 2026). It replaces the earlier simulator's incorrect tool-axis convention and starts the requested next milestone.

> **DEVELOPMENT PREVIEW ONLY — NOT FOR MACHINE CONTROL.** No STM32 serial connection, no G-code, no motion segment output, no wheel motor control, no physical probing, and no validated grinding trajectory. Do not connect this software to the machine to move motors.

## What this milestone implements

1. **Updated coordinate convention:** tool axis is Y; helix following is A synchronized with Y. X moves the tool head left/right; Z moves the wheel head up/down; C is the vertical swivel.
2. **Single machine configuration:** all machine dimensions, axes, tentative travels, steps/unit, speed/acceleration limits, holder, wheel stations, tool limits, grinding sequence, probe meanings, and protocol-v4 metadata are in `machine_config.json`.
3. **3D machine layout:** shows the Ø50 × 40 mm holder with 15 mm taper to Ø40, the tool, and all three Ø150 × 12 mm wheels at X centers 60, 172 and 224 mm.
4. **Step 1 preview:** creates an illustrative raster of contact points over a two-flute flat end-mill end face, using the flat wheel station.
5. **Warnings:** checks X and Z travel against the configured tentative ranges; checks Y only if the measured wheel-center Y datum is supplied; reports a simplified static holder-to-wheel tangent clearance.
6. **Helix measurement preserved:** a three-point-per-flute synthetic A-versus-Y probe demonstration and linear fit are retained, updated to the new tool-axis convention.
7. **Linux support:** PySide6 + Matplotlib with a Linux launch script; no Windows-only path assumptions in the Python source.

## Important missing machine datum

Kaan's document does **not** specify the wheel-center Y coordinate. The application therefore leaves this datum unset by default. The 3D scene uses a **relative contact-aligned layout** to show the components, not an absolute machine-coordinate assembly. The app can generate the illustrative face raster without that datum, but clearly reports that absolute Y travel is unverified. Do not invent this value; ask Kaan or measure it on the assembled machine.

## Flat-cut path interpretation and limitations

The preview samples points across the circular tool end face in its XZ plane. It maps each sampled face point to an illustrative tool-head X position and wheel-head Z position. The current assumptions are C=0 and A=0, and the flat wheel is represented by its nominal near-Y peripheral tangent. A synthetic three-point helix-probe demo is also included; it fits A against Y, not X.

The path is a **contact-point coverage visualization**, not a wheel-center path. The sample spacing is only a visualization parameter, not an approved stepover or feed rate. The 45° finish/rough wheel edges are labelled but their bevel widths/profiles are not modeled because Kaan did not specify those dimensions. The holder clearance is a static nominal gap estimate; the required minimum clearance is not yet known. The software does not check the full swept volume, tool/wheel interference along approach or retract, wheel rotation, grinding forces, or actual abrasive contact geometry.

Before a real path can be approved, Kaan must confirm wheel Y datum, exact flat-face contact orientation, sweep strategy, infeed/depth, approach/retract, feed, overlap, and required clearance. See `docs/QUESTIONS_FOR_KAAN.md`.

## Run on Windows

Open this folder in VS Code. In the terminal, use an existing compatible environment or create one:

```cmd
py -3 -m venv .venv
.venv\Scripts\python.exe -m pip install -r requirements.txt
.venv\Scripts\python.exe check_environment.py
.venv\Scripts\python.exe -m unittest discover -s tests -v
.venv\Scripts\python.exe main.py
```

If the existing venv is one folder above this project, use `..\.venv\Scripts\python.exe` in place of `.venv\Scripts\python.exe`.

You can also run `start_windows.bat` after Python is installed.

## Run on Linux / Raspberry Pi Linux

Install Python 3 and venv support, then from this folder:

```bash
chmod +x start_linux.sh
./start_linux.sh
```

Or manually:

```bash
python3 -m venv .venv
.venv/bin/python -m pip install -r requirements.txt
.venv/bin/python check_environment.py
.venv/bin/python -m unittest discover -s tests -v
.venv/bin/python main.py
```

The Linux script is provided, but this build has not yet been tested on Kaan's Raspberry Pi hardware/OS image. Confirm PySide6 wheel availability for the actual Pi architecture and OS.

## GUI walkthrough

1. Start with 2 flutes, diameter 8 mm, and the example stickout 50 mm. **Replace the example stickout with the actual measured tool stickout.**
2. Click **Generate flat-cut preview**.
3. Inspect the 3D layout: holder, tool, flat wheel, finish wheel and rough wheel.
4. Inspect the sample table and warning panel. The app should report that Y is unverified until wheel-center Y is confirmed.
5. Ask Kaan for the measured wheel-center Y. Only after confirmation, tick the checkbox and enter it. The application calculates the tool-head Y position as `wheel_center_Y - wheel_radius - tool_stickout` and checks the tentative Y travel.
6. Change the diameter to 4 mm and 20 mm to inspect the coverage envelope. Try 3 and 4 flutes to check the UI selector; step 1's end-face coverage is not flute-count dependent.
7. Export CSV only as a labeled simulation artifact. The file begins with `SIMULATION_ONLY,NOT_FOR_MACHINE_CONTROL`.

## Configuration

Edit `machine_config.json` to update machine data. Values are marked tentative where Kaan's document says they are not finalized. Do not hard-code machine dimensions into the Python source.

## Protocol v4 — documented for the next milestone, not implemented

`machine_config.json` records the supplied USB/230400 8N1 framing, COBS, CRC-16/CCITT-FALSE, message IDs, segment limits, queue flow control, status fields, heartbeat, probe, and stop/fault behavior. This milestone does not open a serial port or send any bytes. The next integration phase needs a separately reviewed motion planner, segment generator, flow-control worker, background heartbeat, and robust HOLD/FAULT handling.

## Test

```bash
python -m unittest discover -s tests -v
```

Tests cover configuration consistency, updated Y tool-axis convention, wheel dimensions/stations, end-face raster bounds, X/Y/Z travel checks, Y-unverified behavior, synthetic A-versus-Y helix fitting, and validation of user inputs.

## Application name and release

The application window, project folder, and release package are named **CNC Grinder v2**. This is PC software prototype release 2.0.1; it is not a production CNC controller.

## Build validation status

See `VALIDATION_REPORT.md` for the exact checks run. The pure-Python suite contains 33 passing tests. Four Qt GUI smoke tests are included and run automatically when PySide6 and Matplotlib are installed; they are skipped in environments without PySide6. `check_environment.py` also attempts an offscreen GUI startup check on a computer with the required dependencies. The GUI and Raspberry Pi runtime still need confirmation on the target systems.
