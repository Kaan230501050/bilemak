# CNC Grinder v2 — Validation Report

Release: 2.0.1  
Application/package name: **CNC Grinder v2**  
Source specification: Kaan's *BILEMAK — Machine Data and Next Steps for the PC Software* (22 Nov 2026).

## Checks completed in this build environment

- Python syntax compilation: passed for all application and test modules.
- Automated unit/static tests: **33 passed**.
- Qt GUI smoke tests: **4 skipped** because PySide6 is not installed in this build environment. They are included and will run automatically where PySide6 and Matplotlib are installed.
- Machine configuration JSON: loads and validates.
- Flat-face preview core: generates a clipped end-face contact-point raster for the default two-flute, Ø8 mm, 50 mm example stickout.
- Default X range: 56…64 mm; Z range: −4…+4 mm.
- Wheel-center Y: intentionally unset because Kaan's document does not provide it; absolute Y travel is reported unverified.
- Synthetic three-point helix demonstration: uses A-versus-Y readings, not A-versus-X.
- GUI startup source review found and fixed an initialization-order bug: the subtitle previously read `self.flutes` before the selector was created.
- Added a regression test to prevent the flute-selector initialization-order bug from returning.
- CSV export is disabled when the preview reports configured axis/geometry errors.
- GUI control ranges, flute options, holder dimensions, and wheel station labels read from `machine_config.json` rather than duplicating those machine values in the UI.
- `check_environment.py` includes an offscreen Qt startup test for the application window, four tabs, generated preview, and 3D geometry. It could not be executed here without PySide6.

## Requirements coverage

| Kaan's request | Status | Qualification |
|---|---|---|
| Change tool axis to Y; helix uses A/Y | Implemented and covered by core tests | Geometry and config tests cover this convention. |
| Keep machine values in one config file | Implemented and covered by config tests | Tentative assumptions are labelled in the config. |
| Show holder and all three wheels in 3D | Implemented in GUI source; runtime test pending | Relative contact-aligned layout, not an absolute machine-coordinate assembly because wheel-center Y is missing; 45° bevel widths/profiles are not modeled because they are unspecified. |
| Step 1 flat-face wheel path for a 2-flute tool | Partial / visualization only | Current output is an illustrative contact-point raster, not a validated wheel-center trajectory or machining path. Sweep strategy, infeed, feed, overlap and approach/retract are not supplied. |
| Warn for holder collision and axis travel | Partial | X/Z checks are implemented; Y check requires measured wheel-center Y. Holder check is a simplified static tangent-clearance estimate, not swept-volume collision detection. |
| Run on Linux / Raspberry Pi | Launcher and dependencies included; runtime test pending | Not executed on the target Raspberry Pi OS/hardware; PySide6 wheel availability must be confirmed for the actual Pi architecture and OS. |

## Checks not completed

- The Qt GUI was not launched in this build environment because PySide6 is unavailable. The initialization-order issue found by source review was corrected, but the four GUI smoke tests still need to pass on a Windows/Linux computer with the requirements installed.
- Linux runtime compatibility on the actual Raspberry Pi has not been verified.
- No STM32, motors, probes, wheel motor, or E-stop hardware were connected or tested.
- No physical grinding, wheel-contact physics, swept-volume collision simulation, or machine-safety validation was performed.

## Open machine data

Kaan's document does not specify the wheel-center Y coordinate, exact flat-face sweep strategy, infeed/depth, feed, overlap, approach/retract distances, or required holder clearance. It also needs clarification on the relationship between the holder-face machine-zero reference and the Y=0 rear-most position. See `docs/QUESTIONS_FOR_KAAN.md`.

**Do not connect this release to the STM32 or use exported CSV points to operate the machine.**
