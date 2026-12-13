"""CNC Grinder v2: machine layout and flat end-face preview.

This milestone is a Linux-capable, offline visualization application. It does not
communicate with the STM32 or produce executable machine instructions.
"""
from __future__ import annotations

import csv
import math
from pathlib import Path

from matplotlib.backends.backend_qtagg import FigureCanvasQTAgg
from matplotlib.figure import Figure
from PySide6.QtCore import Qt
from PySide6.QtWidgets import (
    QApplication, QAbstractItemView, QCheckBox, QComboBox, QDoubleSpinBox,
    QFileDialog, QFormLayout, QGroupBox, QHBoxLayout, QHeaderView, QLabel,
    QLineEdit, QMainWindow, QMessageBox, QPlainTextEdit, QPushButton,
    QSplitter, QTabWidget, QTableWidget, QTableWidgetItem, QVBoxLayout, QWidget,
)

from machine_geometry import (
    FlatCutReport, generate_flat_cut_preview, load_machine_config,
    machine_data_rows, simulate_three_point_helix_probe,
)


APP_STYLE = """
QMainWindow, QWidget { background: #101722; color: #e7edf5; font-family: 'Segoe UI', Arial; font-size: 12px; }
QLabel#Title { font-size: 22px; font-weight: 700; color: #ffffff; }
QLabel#SubTitle { color: #9fb0c5; }
QLabel#Warning { color: #ffd18a; background: #392b17; border: 1px solid #775627; border-radius: 7px; padding: 9px; }
QLabel#Status { color: #9de5c5; background: #18372f; border-radius: 7px; padding: 8px; font-weight: 700; }
QGroupBox { border: 1px solid #35475e; border-radius: 8px; margin-top: 12px; padding: 10px; font-weight: 700; }
QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 5px; }
QPushButton { background: #244968; border: 1px solid #47759b; border-radius: 6px; padding: 8px 12px; font-weight: 700; }
QPushButton:hover { background: #315f83; }
QPushButton:disabled { background: #293442; color: #8391a3; border-color: #3b4654; }
QDoubleSpinBox, QComboBox { background: #1a2635; border: 1px solid #43566d; border-radius: 5px; padding: 5px; min-height: 22px; }
QTabWidget::pane { border: 1px solid #35475e; border-radius: 6px; }
QTabBar::tab { background: #1b293a; padding: 9px 14px; margin-right: 3px; border-top-left-radius: 5px; border-top-right-radius: 5px; }
QTabBar::tab:selected { background: #315777; }
QTableWidget { background: #152130; gridline-color: #35475e; alternate-background-color: #1a2a3d; }
QHeaderView::section { background: #25384d; padding: 6px; border: 0; font-weight: 700; }
QCheckBox { spacing: 8px; }
"""


class MachineWindow(QMainWindow):
    def __init__(self):
        super().__init__()
        self.config_path = Path(__file__).resolve().parent / "machine_config.json"
        self.config = load_machine_config(self.config_path)
        self.report: FlatCutReport | None = None
        self.setWindowTitle("CNC Grinder v2 | Machine Geometry Preview — Simulation Only")
        self.resize(1450, 900)
        self._build_ui()
        self.generate_preview(show_message=False)

    def _build_ui(self):
        central = QWidget()
        self.setCentralWidget(central)
        root = QVBoxLayout(central)
        root.setContentsMargins(14, 12, 14, 12)
        root.setSpacing(10)

        title = QLabel("CNC GRINDER V2")
        title.setObjectName("Title")
        initial_flutes = int(self.config["tool"]["initial_development_flutes"])
        self.subtitle = QLabel(
            f"PC-side development milestone • {initial_flutes}-flute end mill • Step 1: flat end-face preview"
        )
        self.subtitle.setObjectName("SubTitle")
        root.addWidget(title)
        root.addWidget(self.subtitle)

        notice = QLabel(
            "SIMULATION / GEOMETRY PREVIEW ONLY — no STM32 connection, no G-code, "
            "no motor commands. Dimensions are tentative. The wheel-center Y datum "
            "is missing from the machine document."
        )
        notice.setObjectName("Warning")
        notice.setWordWrap(True)
        root.addWidget(notice)

        splitter = QSplitter(Qt.Orientation.Horizontal)
        root.addWidget(splitter, 1)

        left = QWidget()
        left_layout = QVBoxLayout(left)
        left_layout.setContentsMargins(0, 0, 6, 0)
        splitter.addWidget(left)

        tool_group = QGroupBox("Flat-cut preview inputs")
        form = QFormLayout(tool_group)

        self.flutes = QComboBox()
        supported_flutes = self.config["tool"]["supported_flutes"]
        self.flutes.addItems([str(value) for value in supported_flutes])
        self.flutes.setCurrentText(str(self.config["tool"]["initial_development_flutes"]))
        self.flutes.currentTextChanged.connect(
            lambda value: self.subtitle.setText(
                f"PC-side development milestone • {value}-flute end mill • Step 1: flat end-face preview"
            )
        )

        self.diameter = QDoubleSpinBox()
        self.diameter.setRange(
            float(self.config["tool"]["diameter_min_mm"]),
            float(self.config["tool"]["diameter_max_mm"]),
        )
        self.diameter.setDecimals(2)
        self.diameter.setSingleStep(0.5)
        self.diameter.setValue(float(self.config["tool"]["example_diameter_mm_for_preview_only"]))
        self.diameter.setSuffix(" mm")
        self.diameter.setToolTip("8 mm is an example preview value. Enter the measured test-tool diameter.")

        self.stickout = QDoubleSpinBox()
        self.stickout.setRange(
            float(self.config["tool"]["stickout_min_mm_tentative"]),
            float(self.config["tool"]["stickout_max_mm"]),
        )
        self.stickout.setDecimals(2)
        self.stickout.setSingleStep(1.0)
        self.stickout.setValue(float(self.config["tool"]["example_stickout_mm_for_preview_only"]))
        self.stickout.setSuffix(" mm")
        self.stickout.setToolTip("50 mm is an example only. Replace it with the measured stickout from holder face to tool tip.")

        self.sample_step = QDoubleSpinBox()
        self.sample_step.setRange(
            float(self.config["flat_cut_preview"].get("sample_step_min_mm", 0.25)),
            float(self.config["flat_cut_preview"].get("sample_step_max_mm", 6.0)),
        )
        self.sample_step.setDecimals(2)
        self.sample_step.setSingleStep(0.25)
        self.sample_step.setValue(float(self.config["flat_cut_preview"]["raster_sample_step_mm"]))
        self.sample_step.setSuffix(" mm")

        self.use_wheel_y = QCheckBox("I have a confirmed wheel-center Y measurement")
        self.wheel_y = QLineEdit()
        self.wheel_y.setPlaceholderText("Not supplied — enter measured value")
        self.wheel_y.setEnabled(False)
        self.use_wheel_y.toggled.connect(self.wheel_y.setEnabled)

        self.primary_angle = QDoubleSpinBox()
        self.primary_angle.setRange(
            float(self.config["angles"]["primary_clearance_min_deg"]),
            float(self.config["angles"]["primary_clearance_max_deg"]),
        )
        self.primary_angle.setDecimals(1)
        self.primary_angle.setValue(float(self.config["angles"]["primary_clearance_default_deg"]))
        self.primary_angle.setSuffix("°")

        form.addRow("Tool flutes:", self.flutes)
        form.addRow("Tool diameter:", self.diameter)
        form.addRow("Measured stickout:", self.stickout)
        form.addRow("Visualization sample spacing:", self.sample_step)
        form.addRow("Wheel center Y:", self.use_wheel_y)
        form.addRow("Confirmed wheel Y value:", self.wheel_y)
        form.addRow("Primary clearance (later step):", self.primary_angle)
        left_layout.addWidget(tool_group)

        probe_group = QGroupBox("Helix measurement — synthetic demonstration")
        probe_layout = QVBoxLayout(probe_group)
        self.probe_button = QPushButton("Simulate 3-point A/Y probe")
        self.probe_button.clicked.connect(self.run_helix_probe_demo)
        self.probe_result_label = QLabel(
            "No probe simulation yet. This uses fabricated readings, not physical probes."
        )
        self.probe_result_label.setWordWrap(True)
        probe_layout.addWidget(self.probe_button)
        probe_layout.addWidget(self.probe_result_label)
        left_layout.addWidget(probe_group)

        button_row = QHBoxLayout()
        self.generate_button = QPushButton("Generate flat-cut preview")
        self.generate_button.clicked.connect(self.generate_preview)
        self.export_button = QPushButton("Export SIMULATION CSV")
        self.export_button.clicked.connect(self.export_csv)
        button_row.addWidget(self.generate_button)
        button_row.addWidget(self.export_button)
        left_layout.addLayout(button_row)

        config_button = QPushButton("Reload machine_config.json")
        config_button.clicked.connect(self.reload_config)
        left_layout.addWidget(config_button)

        self.status = QLabel("Preview not generated")
        self.status.setObjectName("Status")
        self.status.setWordWrap(True)
        left_layout.addWidget(self.status)

        self.report_text = QLabel("Generate a preview to see axis checks and warnings.")
        self.report_text.setWordWrap(True)
        self.report_text.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
        left_layout.addWidget(self.report_text)
        left_layout.addStretch(1)

        self.tabs = QTabWidget()
        splitter.addWidget(self.tabs)
        splitter.setSizes([390, 1020])

        self.figure = Figure(figsize=(9, 7), tight_layout=True)
        self.canvas = FigureCanvasQTAgg(self.figure)
        self.tabs.addTab(self.canvas, "3D Machine Layout")

        self.path_table = QTableWidget(0, 7)
        self.path_table.setHorizontalHeaderLabels([
            "Sample", "Face X (mm)", "Face Z (mm)", "Machine X (mm)",
            "Machine Y (mm)", "Machine Z (mm)", "A / C (deg)"
        ])
        self.path_table.horizontalHeader().setSectionResizeMode(QHeaderView.ResizeMode.ResizeToContents)
        self.path_table.setAlternatingRowColors(True)
        self.path_table.setEditTriggers(QAbstractItemView.EditTrigger.NoEditTriggers)
        self.tabs.addTab(self.path_table, "Flat Cut Samples")

        self.machine_table = QTableWidget(0, 4)
        self.machine_table.setHorizontalHeaderLabels(["Axis", "Function", "Travel", "Steps / speed / acceleration"])
        self.machine_table.horizontalHeader().setSectionResizeMode(QHeaderView.ResizeMode.ResizeToContents)
        self.machine_table.setEditTriggers(QAbstractItemView.EditTrigger.NoEditTriggers)
        self.tabs.addTab(self.machine_table, "Machine Data")

        self.notes = QPlainTextEdit()
        self.notes.setReadOnly(True)
        self.notes.setLineWrapMode(QPlainTextEdit.LineWrapMode.WidgetWidth)
        self.tabs.addTab(self.notes, "Assumptions & Questions")

        self._populate_machine_table()
        self._populate_notes()

    def _populate_machine_table(self):
        rows = machine_data_rows(self.config)
        wheel_rows = []
        for wheel in self.config["wheels"]["items"]:
            wheel_rows.append((
                wheel["name"],
                f"{wheel['edge']} edge; Ø{self.config['wheels']['diameter_mm']} × {self.config['wheels']['thickness_mm']} mm",
                f"X center {wheel['center_x_mm']} mm",
                f"Used for steps {', '.join(map(str, wheel['used_for_steps']))}"
            ))
        holder = self.config["holder"]
        extra_rows = [
            ("Holder", f"Ø{holder['body_diameter_mm']} body; {holder['total_length_mm']} mm long",
             f"{holder['taper_length_mm']} mm taper", f"Front Ø{holder['front_face_diameter_mm']} mm"),
            ("Tool range", f"Ø{self.config['tool']['diameter_min_mm']}–{self.config['tool']['diameter_max_mm']} mm",
             f"Stickout {self.config['tool']['stickout_min_mm_tentative']}–{self.config['tool']['stickout_max_mm']} mm", "Carbide flat end mills"),
            ("Controller", "1 ms motion segments", f"Max {self.config['controller_limits']['max_steps_per_axis_per_segment']} steps/axis/segment",
             f"Queue target {self.config['controller_limits']['queue_target_segments']} segments"),
            ("PC ↔ STM32", f"Protocol v{self.config['pc_stm32_protocol']['version']}",
             f"{self.config['pc_stm32_protocol']['baud']} baud 8N1", "Documented only; not connected"),
        ]
        combined = rows + wheel_rows + extra_rows
        self.machine_table.setRowCount(len(combined))
        for r, row in enumerate(combined):
            for c, value in enumerate(row):
                self.machine_table.setItem(r, c, QTableWidgetItem(str(value)))

    def _populate_notes(self):
        wheels = self.config["wheels"]
        holder = self.config["holder"]
        protocol = self.config["pc_stm32_protocol"]
        text = (
            "COORDINATE CONVENTION\n"
            "• Tool axis is Y; helix following is A synchronized with Y.\n"
            "• X moves the tool head left/right; Y moves the tool head along the tool axis; Z moves the wheel head up/down.\n"
            "• Machine zero is the holder front-face center; C=0 points toward the wheel periphery.\n\n"
            "HOLDER\n"
            f"• Ø{holder['body_diameter_mm']} mm body, {holder['total_length_mm']} mm total stickout; "
            f"last {holder['taper_length_mm']} mm tapers to Ø{holder['front_face_diameter_mm']} mm.\n\n"
            "WHEELS\n"
            f"• Three Ø{wheels['diameter_mm']} × {wheels['thickness_mm']} mm diamond wheels, "
            f"spindle axis {wheels['spindle_axis']}, peripheral grinding.\n"
            "• X centers: " + ", ".join(
                f"{wheel['name'].lower()} {float(wheel['center_x_mm']):g} mm"
                for wheel in wheels["items"]
            ) + ".\n"
            "• Wheel-center Y is NOT included in Kaan's document. Absolute Y travel cannot be certified until supplied.\n"
            "• Finish/rough wheels are labelled as 45° edge, but the bevel width/profile is not specified and is not modeled.\n\n"
            "CURRENT DEVELOPMENT SCOPE\n"
            "• Step 1 only: illustrative flat end-face contact raster for a two-flute flat end mill.\n"
            "• Steps 2–5 are not implemented. No wheel-contact physics, feed planner, G-code, or machine commands.\n"
            f"• Static nominal holder-to-wheel gap estimate: {self.stickout.value():.1f} mm. Minimum required clearance is not specified; this is not a collision-safety pass. Full swept-volume collision detection is not implemented.\n\n"
            "QUESTIONS FOR KAAN\n"
            "1. What are the measured Y center coordinates of all three wheels (or their common spindle datum)?\n"
            "2. Confirm the X travel datum and whether 0…300 mm is the correct usable range.\n"
            "3. Confirm C-axis travel limits and positive rotation direction.\n"
            "4. Confirm the intended flat-face grinding contact orientation and exact sweep strategy.\n"
            "5. What are the required approach/retract clearance, depth of cut, feed rate, and raster overlap?\n"
            "6. Confirm the actual tool stickout and the wheel/holder collision clearance requirement.\n"
            "7. Confirm the exact wheel center Z and whether all wheels share the same Y/Z center.\n\n"
            f"STM32 PROTOCOL\n• Protocol v{protocol['version']} is documented in machine_config.json only. "
            "Serial communication is deliberately not implemented in this milestone."
        )
        self.notes.setPlainText(text)

    def run_helix_probe_demo(self):
        try:
            result = simulate_three_point_helix_probe(
                diameter_mm=float(self.diameter.value()),
                helix_angle_deg=float(self.config["tool"]["example_helix_angle_deg_for_probe_demo"]),
                flutes=int(self.flutes.currentText()),
                travel_y_mm=float(self.config["tool"]["probe_demo_travel_y_mm"]),
            )
        except ValueError as exc:
            QMessageBox.warning(self, "Probe simulation failed", str(exc))
            return
        offsets = ", ".join(f"F{i + 1}: {a:.3f}°" for i, a in enumerate(result.flute_offsets_deg))
        self.probe_result_label.setText(
            f"Synthetic readings: {len(result.readings)} (3 per flute)\n"
            f"Fitted helix angle: {result.helix_angle_deg:.3f}°\n"
            f"Fitted starting offsets: {offsets}\n\n"
            "A is fitted against Y, matching the updated machine axis convention. "
            "These are fabricated demonstration readings, not sensor measurements."
        )

    def _current_wheel_y(self):
        if not self.use_wheel_y.isChecked():
            return None
        raw = self.wheel_y.text().strip()
        if not raw:
            raise ValueError("Enter the measured wheel-center Y coordinate supplied by Kaan before enabling Y-axis validation.")
        try:
            return float(raw)
        except ValueError as exc:
            raise ValueError("Wheel-center Y must be a numeric measurement in millimeters.") from exc

    def generate_preview(self, show_message=True):
        try:
            report = generate_flat_cut_preview(
                self.config,
                diameter_mm=float(self.diameter.value()),
                stickout_mm=float(self.stickout.value()),
                flutes=int(self.flutes.currentText()),
                wheel_center_y_mm=self._current_wheel_y(),
                sample_step_mm=float(self.sample_step.value()),
            )
        except (ValueError, KeyError, TypeError) as exc:
            self.report = None
            self.status.setText("PREVIEW REJECTED — check inputs")
            self.report_text.setText(str(exc))
            self.export_button.setEnabled(False)
            if show_message:
                QMessageBox.warning(self, "Cannot generate preview", str(exc))
            return

        self.report = report
        # Do not allow exporting even a simulation CSV when the configured
        # axis checks already report an out-of-travel / geometry error.
        self.export_button.setEnabled(bool(report.points) and not report.errors)
        self._populate_path_table(report)
        self._draw_scene(report)

        if report.errors:
            self.status.setText(f"WARNING — {len(report.errors)} axis / geometry error(s)")
        elif not report.y_axis_verified:
            self.status.setText("PARTIAL CHECK — Y datum missing; absolute machine Y is unverified")
        else:
            self.status.setText("PREVIEW GENERATED — simulation only; review all warnings")

        lines = [
            f"Flutes: {self.flutes.currentText()} | Diameter: {self.diameter.value():.2f} mm | Stickout: {self.stickout.value():.2f} mm",
            f"Flat wheel: X center {self._flat_wheel()['center_x_mm']:.2f} mm | Ø{self.config['wheels']['diameter_mm']} × {self.config['wheels']['thickness_mm']} mm",
            f"Samples: {len(report.points)} | Machine X range: {report.x_range_mm[0]:.3f} … {report.x_range_mm[1]:.3f} mm",
            f"Machine Z range: {report.z_range_mm[0]:.3f} … {report.z_range_mm[1]:.3f} mm",
            f"Machine Y head position: {'UNSET' if report.y_value_mm is None else f'{report.y_value_mm:.3f} mm'}",
            f"Simplified static holder clearance: {report.holder_clearance_mm:.3f} mm (nominal contact pose only)",
        ]
        if report.errors:
            lines.append("\nERRORS:\n" + "\n".join("• " + e for e in report.errors[:20]))
        if report.warnings:
            lines.append("\nWARNINGS:\n" + "\n".join("• " + w for w in report.warnings))
        self.report_text.setText("\n".join(lines))
        self.tabs.setCurrentIndex(0)
        if show_message:
            QMessageBox.information(
                self, "Preview generated",
                "The flat-face visualization was generated. It is not a validated machining path. "
                "Read the warning panel, especially the missing wheel-center Y datum."
            )

    def _flat_wheel(self):
        return next(w for w in self.config["wheels"]["items"] if w["id"] == "flat")

    def _populate_path_table(self, report: FlatCutReport):
        # Show a manageable subset, including the first and last points.
        pts = report.points
        if len(pts) > 60:
            indices = sorted(set(round(i * (len(pts) - 1) / 59) for i in range(60)))
            shown = [pts[i] for i in indices]
        else:
            shown = list(pts)
        self.path_table.setRowCount(len(shown))
        for r, p in enumerate(shown):
            vals = [
                str(p.index), f"{p.face_x_mm:.3f}", f"{p.face_z_mm:.3f}",
                f"{p.machine_x_mm:.3f}", "UNSET" if p.machine_y_mm is None else f"{p.machine_y_mm:.3f}",
                f"{p.machine_z_mm:.3f}", f"{p.a_deg:.3f} / {p.c_deg:.3f}",
            ]
            for c, value in enumerate(vals):
                self.path_table.setItem(r, c, QTableWidgetItem(value))
        self.path_table.resizeColumnsToContents()

    @staticmethod
    def _cylinder_x(ax, center_x, center_y, center_z, radius, thickness, color, alpha=0.25):
        import numpy as np
        theta = np.linspace(0, 2 * math.pi, 48)
        x = np.linspace(center_x - thickness / 2, center_x + thickness / 2, 2)
        X, T = np.meshgrid(x, theta)
        Y = center_y + radius * np.cos(T)
        Z = center_z + radius * np.sin(T)
        ax.plot_surface(X, Y, Z, color=color, alpha=alpha, linewidth=0, shade=True)
        for end_x in (center_x - thickness / 2, center_x + thickness / 2):
            yy = center_y + radius * np.cos(theta)
            zz = center_z + radius * np.sin(theta)
            ax.plot([end_x] * len(theta), yy, zz, color=color, alpha=min(1.0, alpha + 0.25), linewidth=0.7)

    @staticmethod
    def _cylinder_y(ax, center_x, y0, y1, center_z, radius, color, alpha=0.6):
        import numpy as np
        theta = np.linspace(0, 2 * math.pi, 48)
        ys = np.linspace(y0, y1, 2)
        T, Y = np.meshgrid(theta, ys)
        X = center_x + radius * np.cos(T)
        Z = center_z + radius * np.sin(T)
        ax.plot_surface(X, Y, Z, color=color, alpha=alpha, linewidth=0, shade=True)

    def _draw_scene(self, report: FlatCutReport):
        import numpy as np
        self.figure.clear()
        ax = self.figure.add_subplot(111, projection="3d")
        wheel_cfg = self.config["wheels"]
        wheel_r = wheel_cfg["diameter_mm"] / 2.0
        wheel_y_display = self.stickout.value() + wheel_r
        wheel_z = float(wheel_cfg["center_z_mm"])
        wheel_t = float(wheel_cfg["thickness_mm"])
        holder = self.config["holder"]
        wheel_x = float(self._flat_wheel()["center_x_mm"])
        stickout = float(self.stickout.value())
        diameter = float(self.diameter.value())

        # Holder: Ø50 x 25 mm straight body, then 15 mm taper to Ø40 front face.
        body_len = float(holder["body_straight_length_mm"])
        taper_len = float(holder["taper_length_mm"])
        holder_len = float(holder["total_length_mm"])
        self._cylinder_y(ax, wheel_x, -holder_len, -taper_len, 0.0,
                         float(holder["body_diameter_mm"]) / 2.0, "#8d9aaa", 0.52)
        # Taper rendered as a stack of short cylinders for clear visual taper.
        import numpy as np
        theta = np.linspace(0, 2 * math.pi, 48)
        ys = np.linspace(-taper_len, 0.0, 12)
        T, Y = np.meshgrid(theta, ys)
        r0 = float(holder["body_diameter_mm"]) / 2.0
        r1 = float(holder["front_face_diameter_mm"]) / 2.0
        R = r0 + (r1 - r0) * ((Y + taper_len) / taper_len)
        X = wheel_x + R * np.cos(T)
        Z = R * np.sin(T)
        ax.plot_surface(X, Y, Z, color="#b7c2ce", alpha=0.58, linewidth=0, shade=True)

        # Tool shank from holder face (local Y=0) to its end face.
        self._cylinder_y(ax, wheel_x, 0.0, stickout, 0.0, diameter / 2.0, "#4ba8d8", 0.65)
        ax.text(
            wheel_x + 12, -holder_len / 2, 0,
            f"Holder Ø{holder['body_diameter_mm']:g} / Ø{holder['front_face_diameter_mm']:g} mm",
            fontsize=8, color="#e8edf5"
        )
        flute_count = int(self.flutes.currentText())
        ax.text(wheel_x + 12, max(1.0, stickout * 0.55), diameter / 2 + 3,
                f"{flute_count}-flute end mill Ø{diameter:.1f}", fontsize=8, color="#8edaff")

        # Three wheels share the horizontal X spindle. Their Y is placed in a
        # contact-aligned relative view because the absolute Y datum is unknown.
        for wheel in wheel_cfg["items"]:
            self._cylinder_x(
                ax, float(wheel["center_x_mm"]), wheel_y_display, wheel_z,
                wheel_r, wheel_t, "#e6b85c" if wheel["id"] == "flat" else "#8595aa", 0.22
            )
            edge_label = "Flat edge" if wheel["edge"] == "flat" else f"{wheel['edge']} edge"
            ax.text(float(wheel["center_x_mm"]), wheel_y_display + 4, wheel_z + wheel_r + 5,
                    f"{wheel['name']}\n{edge_label}\nX={wheel['center_x_mm']} mm", fontsize=8, color="#e8edf5")

        # End-face outline and tooth reference rays for the selected flute count.
        face_theta = np.linspace(0, 2 * math.pi, 120)
        face_r = diameter / 2.0
        ax.plot(wheel_x + face_r * np.cos(face_theta), [stickout] * len(face_theta),
                face_r * np.sin(face_theta), color="#f4f7fb", linewidth=1.6, label="Tool end face")
        for flute_index in range(flute_count):
            angle = math.radians(360.0 * flute_index / flute_count)
            ax.plot([wheel_x, wheel_x + face_r * math.cos(angle)],
                    [stickout, stickout],
                    [0.0, face_r * math.sin(angle)], color="#ff8f70", linewidth=2.0)

        # Contact-point raster in the tool-face plane (relative visualization coords).
        path_x = [wheel_x + p.face_x_mm for p in report.points]
        path_y = [stickout - 0.2] * len(report.points)
        path_z = [p.face_z_mm for p in report.points]
        ax.plot(path_x, path_y, path_z, color="#64f0bd", linewidth=1.0, alpha=0.9,
                label="Illustrative flat-face raster")
        ax.scatter(path_x[::max(1, len(path_x)//100)], path_y[::max(1, len(path_y)//100)],
                   path_z[::max(1, len(path_z)//100)], color="#64f0bd", s=8)

        ax.set_xlabel("X (mm)")
        ax.set_ylabel("Y (mm, local holder-face frame)")
        ax.set_zlabel("Z (mm)")
        ax.set_title("CNC Grinder v2 — relative machine layout")
        wheel_x_centers = [float(item["center_x_mm"]) for item in wheel_cfg["items"]]
        x_margin = wheel_r + 10.0
        x_min = min(wheel_x_centers) - x_margin
        x_max = max(wheel_x_centers) + x_margin
        y_min = -holder_len - 10.0
        y_max = stickout + 2.0 * wheel_r + 10.0
        z_limit = wheel_r + 10.0
        ax.set_xlim(x_min, x_max)
        ax.set_ylim(y_min, y_max)
        ax.set_zlim(-z_limit, z_limit)
        ax.view_init(elev=20, azim=-58)
        ax.set_box_aspect((x_max - x_min, y_max - y_min, 2.0 * z_limit))
        ax.legend(loc="upper left", fontsize=8)
        ax.text2D(
            0.02, 0.02,
            "RELATIVE LAYOUT: nominal tangent contact. Absolute wheel-center Y is missing. "
            "45-degree wheel bevel profiles are schematic; this is not a machine-coordinate assembly.",
            transform=ax.transAxes, fontsize=8, color="#c18b39"
        )
        self.canvas.draw_idle()

    def export_csv(self):
        if not self.report:
            return
        filename, _ = QFileDialog.getSaveFileName(
            self, "Export illustrative flat-face path", "CNC_Grinder_v2_flat_cut_SIMULATION_ONLY.csv", "CSV (*.csv)"
        )
        if not filename:
            return
        try:
            with open(filename, "w", newline="", encoding="utf-8-sig") as f:
                writer = csv.writer(f)
                writer.writerow(["SIMULATION_ONLY", "NOT_FOR_MACHINE_CONTROL"])
                writer.writerow([
                    "sample", "face_x_mm", "face_z_mm", "machine_x_mm",
                    "machine_y_mm", "machine_z_mm", "a_deg", "c_deg", "classification"
                ])
                for p in self.report.points:
                    writer.writerow([
                        p.index, f"{p.face_x_mm:.6f}", f"{p.face_z_mm:.6f}",
                        f"{p.machine_x_mm:.6f}", "" if p.machine_y_mm is None else f"{p.machine_y_mm:.6f}",
                        f"{p.machine_z_mm:.6f}", f"{p.a_deg:.6f}", f"{p.c_deg:.6f}",
                        "ILLUSTRATIVE_END_FACE_CONTACT_POINT_NOT_MACHINE_PATH"
                    ])
            QMessageBox.information(self, "Export complete", "Simulation-only CSV exported. It is not a machine program.")
        except OSError as exc:
            QMessageBox.warning(self, "Export failed", str(exc))

    def reload_config(self):
        try:
            self.config = load_machine_config(self.config_path)
            tool = self.config["tool"]
            self.diameter.setRange(float(tool["diameter_min_mm"]), float(tool["diameter_max_mm"]))
            self.stickout.setRange(float(tool["stickout_min_mm_tentative"]), float(tool["stickout_max_mm"]))
            self.flutes.clear()
            self.flutes.addItems([str(value) for value in tool["supported_flutes"]])
            self.flutes.setCurrentText(str(tool["initial_development_flutes"]))
            preview = self.config["flat_cut_preview"]
            self.sample_step.setRange(float(preview.get("sample_step_min_mm", 0.25)),
                                      float(preview.get("sample_step_max_mm", 6.0)))
            angles = self.config["angles"]
            self.primary_angle.setRange(float(angles["primary_clearance_min_deg"]),
                                        float(angles["primary_clearance_max_deg"]))
            self._populate_machine_table()
            self._populate_notes()
            self.generate_preview(show_message=False)
            QMessageBox.information(self, "Configuration reloaded", "machine_config.json reloaded.")
        except Exception as exc:
            QMessageBox.critical(self, "Configuration error", str(exc))


def run_app():
    app = QApplication.instance() or QApplication([])
    app.setStyle("Fusion")
    app.setStyleSheet(APP_STYLE)
    window = MachineWindow()
    window.show()
    return app.exec()
