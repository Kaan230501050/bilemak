"""CNC Grinder v2 machine geometry and flat end-face preview.

The generated raster is an illustrative contact-point coverage visualization.
It is NOT a validated wheel-center path, feed schedule, G-code, or machine command.
"""
from __future__ import annotations

from dataclasses import dataclass
import json
import math
from pathlib import Path
from typing import Any


@dataclass(frozen=True)
class FlatCutPoint:
    index: int
    face_x_mm: float
    face_z_mm: float
    machine_x_mm: float
    machine_y_mm: float | None
    machine_z_mm: float
    a_deg: float = 0.0
    c_deg: float = 0.0


@dataclass(frozen=True)
class FlatCutReport:
    points: tuple[FlatCutPoint, ...]
    warnings: tuple[str, ...]
    errors: tuple[str, ...]
    y_axis_verified: bool
    holder_clearance_mm: float
    x_range_mm: tuple[float, float]
    y_value_mm: float | None
    z_range_mm: tuple[float, float]

    @property
    def has_axis_errors(self) -> bool:
        return bool(self.errors)

    @property
    def fully_verified(self) -> bool:
        return not self.errors and self.y_axis_verified and not self.warnings


def load_machine_config(path: str | Path = "machine_config.json") -> dict[str, Any]:
    config_path = Path(path)
    if not config_path.exists():
        raise FileNotFoundError(f"Machine configuration not found: {config_path.resolve()}")
    data = json.loads(config_path.read_text(encoding="utf-8"))
    validate_machine_config(data)
    return data


def validate_machine_config(config: dict[str, Any]) -> None:
    required = ("coordinate_system", "axes", "holder", "wheels", "tool", "flat_cut_preview", "pc_stm32_protocol")
    for key in required:
        if key not in config:
            raise ValueError(f"Machine config is missing '{key}'.")
    if config["coordinate_system"].get("tool_axis") != "Y":
        raise ValueError("CNC Grinder v2 requires the configured tool axis to be Y.")
    for axis in ("X", "Y", "Z", "A", "C"):
        if axis not in config["axes"]:
            raise ValueError(f"Machine config is missing axis '{axis}'.")
    wheel_items = config["wheels"].get("items", [])
    wheel_ids = {wheel.get("id") for wheel in wheel_items}
    if len(wheel_items) != 3 or not {"flat", "finish", "rough"}.issubset(wheel_ids):
        raise ValueError("Machine config must define flat, finish, and rough wheels.")
    if config["wheels"].get("diameter_mm", 0) <= 0 or config["wheels"].get("thickness_mm", 0) <= 0:
        raise ValueError("Wheel dimensions must be positive in machine_config.json.")
    if not isinstance(config["pc_stm32_protocol"].get("version"), int):
        raise ValueError("Machine config must define an integer PC-STM32 protocol version.")


def generate_flat_cut_preview(
    config: dict[str, Any],
    diameter_mm: float = 8.0,
    stickout_mm: float = 50.0,
    flutes: int = 2,
    wheel_center_y_mm: float | None = None,
    sample_step_mm: float | None = None,
) -> FlatCutReport:
    """Create a 2D raster of end-face contact points and tentative axis poses.

    Machine mapping used for this preview:
      X_tool = flat_wheel_center_X - face_X
      Y_tool_head = wheel_center_Y - wheel_radius - tool_stickout
      Z_wheel_head = face_Z
      A = C = 0

    The Y coordinate is intentionally unresolved unless supplied by the user because
    Kaan's document does not specify any wheel-center Y coordinate.
    """
    validate_machine_config(config)
    tool = config["tool"]
    if flutes not in tool["supported_flutes"]:
        raise ValueError("Supported flute counts are 2, 3, and 4.")
    if not math.isfinite(diameter_mm) or not tool["diameter_min_mm"] <= diameter_mm <= tool["diameter_max_mm"]:
        raise ValueError(f"Tool diameter must be between {tool['diameter_min_mm']} and {tool['diameter_max_mm']} mm.")
    if not math.isfinite(stickout_mm) or not tool["stickout_min_mm_tentative"] <= stickout_mm <= tool["stickout_max_mm"]:
        raise ValueError("Tool stickout is outside the tentative 10–200 mm range.")

    wheels = config["wheels"]
    flat = next(w for w in wheels["items"] if w["id"] == "flat")
    radius = diameter_mm / 2.0
    wheel_radius = wheels["diameter_mm"] / 2.0
    wheel_x = float(flat["center_x_mm"])
    preview_cfg = config["flat_cut_preview"]
    step = sample_step_mm if sample_step_mm is not None else preview_cfg["raster_sample_step_mm"]
    step_min = float(preview_cfg.get("sample_step_min_mm", 0.25))
    step_max = float(preview_cfg.get("sample_step_max_mm", 6.0))
    if not math.isfinite(step) or not step_min <= step <= step_max:
        raise ValueError(f"Visualization sample spacing must be between {step_min:g} and {step_max:g} mm.")

    # Generate a zig-zag raster clipped to the circular end face.
    z_values = []
    n_rows = max(1, int(math.ceil((2.0 * radius) / step)))
    for i in range(n_rows + 1):
        z = -radius + (2.0 * radius * i / n_rows)
        z_values.append(z)

    raw: list[tuple[float, float]] = []
    for row_index, z in enumerate(z_values):
        half_chord = math.sqrt(max(0.0, radius * radius - z * z))
        n_cols = max(1, int(math.ceil((2.0 * half_chord) / step)))
        xs = [-half_chord + (2.0 * half_chord * j / n_cols) for j in range(n_cols + 1)]
        if row_index % 2:
            xs.reverse()
        raw.extend((x, z) for x in xs)

    axes = config["axes"]
    x_min = float(axes["X"]["travel_min_mm_assumption"])
    x_max = float(axes["X"]["travel_max_mm_assumption"])
    y_min = float(axes["Y"]["travel_min_mm_assumption"])
    y_max = float(axes["Y"]["travel_max_mm_assumption"])
    z_min = float(axes["Z"]["travel_min_mm"])
    z_max = float(axes["Z"]["travel_max_mm"])

    y_verified = wheel_center_y_mm is not None
    y_head = None
    warnings: list[str] = []
    errors: list[str] = []
    warnings.append(
        "X travel is interpreted as 0…300 mm for this preview; Kaan supplied 300 mm total travel but the exact datum/endpoints must be confirmed."
    )
    warnings.append(
        "Y travel is approximately 0…250 mm and remains tentative until the mechanics are finalized."
    )
    warnings.append(
        "C-axis travel is not defined. This step holds C=0 and does not validate a C-axis movement range."
    )

    if y_verified:
        if not math.isfinite(float(wheel_center_y_mm)):
            raise ValueError("Wheel-center Y must be a finite number.")
        # The wheel periphery's nearest-Y tangent is one radius behind its center.
        y_head = float(wheel_center_y_mm) - wheel_radius - stickout_mm
        if not y_min <= y_head <= y_max:
            errors.append(
                f"Y axis out of travel: calculated tool-head Y={y_head:.3f} mm; "
                f"configured range is {y_min:.3f} to {y_max:.3f} mm."
            )
    else:
        warnings.append(
            "Y AXIS UNVERIFIED: wheel-center Y is not specified in Kaan's document. "
            "Enter the measured wheel-center Y before accepting absolute machine coordinates."
        )

    # At nominal tangent contact, the holder front face is one stickout length
    # behind the wheel's nearest-Y tangent. This is a static estimate only.
    holder_clearance = stickout_mm
    required_clearance = config["holder"].get("minimum_required_clearance_mm")
    if holder_clearance <= 0:
        errors.append("Holder collision: non-positive gap between holder face and wheel tangent plane.")
    elif required_clearance is None:
        warnings.append(
            f"Static nominal holder-to-wheel gap estimate: {holder_clearance:.3f} mm. "
            "Kaan has not specified the required minimum clearance, so this is NOT a collision-safety pass. "
            "Full swept-volume and approach/retract collision checks are not implemented."
        )
    elif holder_clearance < float(required_clearance):
        errors.append(
            f"Holder clearance below configured minimum: {holder_clearance:.3f} mm < "
            f"{float(required_clearance):.3f} mm."
        )
    else:
        warnings.append(
            f"Static nominal holder-to-wheel gap estimate: {holder_clearance:.3f} mm; "
            f"configured minimum is {float(required_clearance):.3f} mm. "
            "Full swept-volume and approach/retract collision checks are not implemented."
        )

    points: list[FlatCutPoint] = []
    for idx, (face_x, face_z) in enumerate(raw):
        # Move the tool-head center so the selected face point aligns with the
        # flat wheel's X center; move the wheel head in Z to the face row.
        machine_x = wheel_x - face_x
        machine_z = face_z
        if not x_min <= machine_x <= x_max:
            errors.append(
                f"X axis out of travel at sample {idx}: X={machine_x:.3f} mm; "
                f"configured range is {x_min:.3f} to {x_max:.3f} mm."
            )
        if not z_min <= machine_z <= z_max:
            errors.append(
                f"Z axis out of travel at sample {idx}: Z={machine_z:.3f} mm; "
                f"configured range is {z_min:.3f} to {z_max:.3f} mm."
            )
        points.append(FlatCutPoint(idx, face_x, face_z, machine_x, y_head, machine_z, 0.0, 0.0))

    if not errors:
        warnings.append(
            "Path is an illustrative end-face contact raster, not a validated wheel-center path, "
            "feed schedule, collision-proof trajectory, G-code, or executable machine command."
        )

    x_values = [p.machine_x_mm for p in points]
    z_values_all = [p.machine_z_mm for p in points]
    return FlatCutReport(
        tuple(points), tuple(dict.fromkeys(warnings)), tuple(dict.fromkeys(errors)),
        y_verified, holder_clearance,
        (min(x_values), max(x_values)), y_head,
        (min(z_values_all), max(z_values_all))
    )


def machine_data_rows(config: dict[str, Any]) -> list[tuple[str, str, str, str]]:
    rows = []
    for axis in ("X", "Y", "Z", "A", "C"):
        item = config["axes"][axis]
        if item["type"] == "linear":
            if "travel_min_mm" in item and "travel_max_mm" in item:
                travel = f"{item['travel_min_mm']} … {item['travel_max_mm']} mm"
            elif "travel_min_mm_assumption" in item and "travel_max_mm_assumption" in item:
                travel = (f"{item['travel_min_mm_assumption']} … {item['travel_max_mm_assumption']} mm "
                          "(range assumption)")
            else:
                travel = f"0 … {item.get('travel_mm_tentative', item.get('travel_mm', '?'))} mm (tentative)"
            velocity = f"{item['max_velocity_mm_s']} mm/s"
            acceleration = f"{item['max_acceleration_mm_s2']} mm/s²"
            steps = f"{item['steps_per_mm']} steps/mm"
        else:
            travel = item.get("travel_status") or item.get("travel") or "undefined"
            velocity = f"{item['max_velocity_deg_s']} °/s"
            acceleration = f"{item['max_acceleration_deg_s2']} °/s²"
            steps = f"{item['steps_per_degree']:.2f} steps/°"
        rows.append((axis, item["description"], travel, f"{steps}; {velocity}; {acceleration}"))
    return rows


@dataclass(frozen=True)
class HelixProbeReading:
    flute: int
    y_mm: float
    a_deg: float


@dataclass(frozen=True)
class HelixProbeResult:
    flute_offsets_deg: tuple[float, ...]
    helix_angle_deg: float
    readings: tuple[HelixProbeReading, ...]


def _helix_slope_deg_per_mm(diameter_mm: float, helix_angle_deg: float) -> float:
    if not math.isfinite(diameter_mm) or diameter_mm <= 0:
        raise ValueError("Probe diameter must be positive.")
    if not math.isfinite(helix_angle_deg) or not 0 < helix_angle_deg < 90:
        raise ValueError("Helix angle must be between 0 and 90 degrees.")
    return math.degrees(2.0 * math.tan(math.radians(helix_angle_deg)) / diameter_mm)


def fit_helix_probe_readings(
    readings: list[HelixProbeReading] | tuple[HelixProbeReading, ...],
    diameter_mm: float,
    flutes: int,
) -> HelixProbeResult:
    """Fit A = offset + slope*Y independently per flute, then average slopes."""
    if flutes not in (2, 3, 4):
        raise ValueError("Supported flute counts are 2, 3, and 4.")
    if not math.isfinite(diameter_mm) or diameter_mm <= 0:
        raise ValueError("Probe diameter must be positive.")
    all_readings = tuple(readings)
    offsets: list[float] = []
    slopes: list[float] = []
    for flute in range(1, flutes + 1):
        group = [r for r in all_readings if r.flute == flute]
        if len(group) < 2:
            raise ValueError(f"Need at least two Y positions for flute {flute}.")
        if not all(math.isfinite(r.y_mm) and math.isfinite(r.a_deg) for r in group):
            raise ValueError("Probe readings must be finite.")
        y_mean = sum(r.y_mm for r in group) / len(group)
        a_mean = sum(r.a_deg for r in group) / len(group)
        denom = sum((r.y_mm - y_mean) ** 2 for r in group)
        if denom < 1e-10:
            raise ValueError(f"Probe Y positions for flute {flute} must differ.")
        slope = sum((r.y_mm - y_mean) * (r.a_deg - a_mean) for r in group) / denom
        slopes.append(slope)
        offsets.append(a_mean - slope * y_mean)
    mean_slope = sum(slopes) / len(slopes)
    helix_angle = math.degrees(math.atan(math.radians(mean_slope) * diameter_mm / 2.0))
    return HelixProbeResult(tuple(offsets), helix_angle, all_readings)


def simulate_three_point_helix_probe(
    diameter_mm: float = 8.0,
    helix_angle_deg: float = 30.0,
    flutes: int = 2,
    travel_y_mm: float = 20.0,
) -> HelixProbeResult:
    """Create deterministic synthetic A-at-Y readings; never reads real sensors."""
    if flutes not in (2, 3, 4):
        raise ValueError("Supported flute counts are 2, 3, and 4.")
    if not math.isfinite(travel_y_mm) or travel_y_mm <= 0:
        raise ValueError("Probe Y travel must be positive.")
    slope = _helix_slope_deg_per_mm(diameter_mm, helix_angle_deg)
    nominal = tuple(i * 360.0 / flutes for i in range(flutes))
    deviations = (0.0, 0.8, -0.6, 1.1)
    readings: list[HelixProbeReading] = []
    y_positions = (0.0, travel_y_mm / 2.0, travel_y_mm)
    for i in range(flutes):
        noise = (0.035 * (i + 1), -0.020 * (i + 1), 0.015 * (i + 1))
        for y, error in zip(y_positions, noise):
            readings.append(HelixProbeReading(
                i + 1, y, nominal[i] + deviations[i] + slope * y + error
            ))
    return fit_helix_probe_readings(readings, diameter_mm, flutes)
