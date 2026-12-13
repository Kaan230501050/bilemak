# BİLEMAK — 5-axis CNC end-mill grinding machine (course project)

Interdisciplinary Design Project, 2026–2027 Fall. Team BİLEMAK: Kaan Alkan, Ahmed S. A. Hagy.

| Folder | Content | Owner |
|---|---|---|
| `firmware/` | STM32 Nucleo-F401RE firmware: step generator (10 µs DDA, 5 axes), inputs, state machine, safe stop, protocol v4 board side | Kaan Alkan |
| `pc-app/` | CNC Grinder v2 PC application (Python + PySide6): machine configuration, 3D layout, flat-cut preview, helix measurement | Ahmed S. A. Hagy |

## Build

Firmware (PlatformIO):
```bash
cd firmware
pio run
```

Firmware unit tests on the PC:
```bash
cd firmware
cc -O2 -DHOST_TEST -Iinclude host_test/test_stepgen.c src/stepgen.c -lm -o test_stepgen && ./test_stepgen
```

PC application:
```bash
cd pc-app
python3 -m venv .venv
.venv/bin/pip install -r requirements.txt
.venv/bin/python -m unittest discover -s tests
.venv/bin/python main.py
```

Protocol between PC and board: `firmware/PROTOCOL.md`.
