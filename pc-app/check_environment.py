"""Dependency, geometry, and Qt GUI startup checks for CNC Grinder v2."""
from importlib import metadata
import os
import sys
from pathlib import Path

from machine_geometry import (
    generate_flat_cut_preview, load_machine_config, simulate_three_point_helix_probe,
)


def main() -> int:
    print("CNC GRINDER V2 — ENVIRONMENT AND GUI SMOKE CHECK")
    print("Python:", sys.version.split()[0])
    missing = []
    for package in ("PySide6", "matplotlib", "numpy"):
        try:
            print(f"{package}: {metadata.version(package)}")
        except metadata.PackageNotFoundError:
            print(f"{package}: MISSING")
            missing.append(package)

    config = load_machine_config(Path(__file__).with_name("machine_config.json"))
    report = generate_flat_cut_preview(config, diameter_mm=8.0, stickout_mm=50.0, flutes=2)
    print("Machine config: OK (tool axis Y, 3 wheels, protocol v4 documented)")
    print(f"Flat-face contact preview: OK ({len(report.points)} samples)")
    probe = simulate_three_point_helix_probe(8.0, 30.0, 2, 20.0)
    print(f"Synthetic A-vs-Y helix fit: OK ({probe.helix_angle_deg:.3f} deg; {len(probe.readings)} fabricated readings)")
    print("Y axis verification:", "configured" if report.y_axis_verified else "NOT VERIFIED — wheel-center Y missing")

    if missing:
        print("Install missing dependencies: python -m pip install -r requirements.txt")
        return 1

    # Use Qt's offscreen platform for a non-interactive widget construction check.
    os.environ["QT_QPA_PLATFORM"] = "offscreen"
    try:
        from PySide6.QtWidgets import QApplication
        from interface import MachineWindow

        app = QApplication.instance() or QApplication([])
        window = MachineWindow()
        app.processEvents()
        if "CNC Grinder v2" not in window.windowTitle():
            raise RuntimeError("Unexpected application window title.")
        if window.tabs.count() != 4:
            raise RuntimeError(f"Expected 4 GUI tabs, found {window.tabs.count()}.")
        if window.report is None or not window.report.points:
            raise RuntimeError("Initial flat-face preview was not generated.")
        if len(window.figure.axes) != 1 or not window.figure.axes[0].collections:
            raise RuntimeError("3D machine layout did not render its geometry.")
        window.close()
        app.processEvents()
        print("GUI startup smoke test: PASSED (window, tabs, preview, 3D geometry)")
    except Exception as exc:
        print(f"GUI startup smoke test: FAILED — {type(exc).__name__}: {exc}")
        return 1

    print("Environment check passed. Run: python main.py")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
