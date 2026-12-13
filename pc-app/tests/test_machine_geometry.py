import json
import math
import unittest
from pathlib import Path

from machine_geometry import (
    HelixProbeReading, fit_helix_probe_readings, generate_flat_cut_preview,
    load_machine_config, simulate_three_point_helix_probe,
)

ROOT = Path(__file__).resolve().parents[1]


class TestCNCGrinderV2ConfigAndFlatCut(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.config = load_machine_config(ROOT / "machine_config.json")

    def test_tool_axis_is_y(self):
        self.assertEqual(self.config["coordinate_system"]["tool_axis"], "Y")

    def test_wheel_positions(self):
        self.assertEqual([w["center_x_mm"] for w in self.config["wheels"]["items"]], [60.0, 172.0, 224.0])

    def test_wheel_dimensions(self):
        self.assertEqual(self.config["wheels"]["diameter_mm"], 150.0)
        self.assertEqual(self.config["wheels"]["thickness_mm"], 12.0)
        wheel_edges = {wheel["id"]: wheel["edge"] for wheel in self.config["wheels"]["items"]}
        self.assertEqual(wheel_edges, {"flat": "flat", "finish": "45 degree", "rough": "45 degree"})
        self.assertIn("not specified", self.config["wheels"]["edge_profile_note"])

    def test_protocol_v4_documented(self):
        self.assertEqual(self.config["pc_stm32_protocol"]["version"], 4)

    def test_default_two_flute_preview_generates(self):
        report = generate_flat_cut_preview(self.config, flutes=2)
        self.assertGreater(len(report.points), 0)
        self.assertTrue(report.y_axis_verified is False)
        self.assertTrue(any("Y AXIS UNVERIFIED" in w for w in report.warnings))

    def test_face_points_inside_circle(self):
        report = generate_flat_cut_preview(self.config, diameter_mm=8.0)
        r = 4.0
        for p in report.points:
            self.assertLessEqual(p.face_x_mm ** 2 + p.face_z_mm ** 2, r ** 2 + 1e-8)

    def test_x_mapping_uses_wheel_x_center(self):
        report = generate_flat_cut_preview(self.config, diameter_mm=8.0)
        for p in report.points:
            self.assertAlmostEqual(p.machine_x_mm + p.face_x_mm, 60.0)

    def test_z_axis_range_passes_for_supported_tools(self):
        report = generate_flat_cut_preview(self.config, diameter_mm=20.0)
        self.assertGreaterEqual(report.z_range_mm[0], -100.0)
        self.assertLessEqual(report.z_range_mm[1], 100.0)
        self.assertFalse(report.has_axis_errors)

    def test_x_axis_range_passes_for_supported_tools(self):
        report = generate_flat_cut_preview(self.config, diameter_mm=20.0)
        self.assertGreaterEqual(report.x_range_mm[0], 0.0)
        self.assertLessEqual(report.x_range_mm[1], 300.0)

    def test_y_machine_coordinate_when_wheel_y_supplied(self):
        # Test value only; not a value supplied by Kaan.
        report = generate_flat_cut_preview(self.config, stickout_mm=50.0, wheel_center_y_mm=200.0)
        self.assertTrue(report.y_axis_verified)
        self.assertAlmostEqual(report.y_value_mm, 75.0)

    def test_y_out_of_travel_warning(self):
        report = generate_flat_cut_preview(self.config, stickout_mm=50.0, wheel_center_y_mm=400.0)
        self.assertTrue(report.has_axis_errors)
        self.assertTrue(any("Y axis out of travel" in e for e in report.errors))

    def test_stickout_static_holder_clearance(self):
        report = generate_flat_cut_preview(self.config, stickout_mm=35.0)
        self.assertAlmostEqual(report.holder_clearance_mm, 35.0)
        self.assertTrue(any("Static nominal holder-to-wheel gap estimate" in w for w in report.warnings))
        self.assertTrue(any("not a collision-safety pass" in w.lower() for w in report.warnings))

    def test_diameter_below_range_rejected(self):
        with self.assertRaises(ValueError):
            generate_flat_cut_preview(self.config, diameter_mm=3.0)

    def test_diameter_above_range_rejected(self):
        with self.assertRaises(ValueError):
            generate_flat_cut_preview(self.config, diameter_mm=21.0)

    def test_stickout_outside_range_rejected(self):
        with self.assertRaises(ValueError):
            generate_flat_cut_preview(self.config, stickout_mm=205.0)

    def test_bad_flute_count_rejected(self):
        with self.assertRaises(ValueError):
            generate_flat_cut_preview(self.config, flutes=5)

    def test_sampling_step_validation(self):
        with self.assertRaises(ValueError):
            generate_flat_cut_preview(self.config, sample_step_mm=10.0)

    def test_x_out_of_travel_is_reported(self):
        config = json.loads(json.dumps(self.config))
        config["axes"]["X"]["travel_max_mm_assumption"] = 61.0
        report = generate_flat_cut_preview(config, diameter_mm=8.0)
        self.assertTrue(report.has_axis_errors)
        self.assertTrue(any("X axis out of travel" in e for e in report.errors))

    def test_z_out_of_travel_is_reported(self):
        config = json.loads(json.dumps(self.config))
        config["axes"]["Z"]["travel_min_mm"] = -2.0
        config["axes"]["Z"]["travel_max_mm"] = 2.0
        report = generate_flat_cut_preview(config, diameter_mm=8.0)
        self.assertTrue(report.has_axis_errors)
        self.assertTrue(any("Z axis out of travel" in e for e in report.errors))

    def test_three_flute_option_generates_same_face_coverage(self):
        two = generate_flat_cut_preview(self.config, flutes=2)
        three = generate_flat_cut_preview(self.config, flutes=3)
        self.assertEqual(len(two.points), len(three.points))

    def test_absolute_y_is_not_assumed_from_config(self):
        report = generate_flat_cut_preview(self.config)
        self.assertIsNone(report.y_value_mm)
        self.assertFalse(report.y_axis_verified)

    def test_machine_config_does_not_guess_wheel_y(self):
        self.assertIsNone(self.config["wheels"]["center_y_mm"])

    def test_synthetic_helix_probe_uses_three_points_per_flute(self):
        result = simulate_three_point_helix_probe(8.0, 30.0, 2, 20.0)
        self.assertEqual(len(result.readings), 6)
        self.assertAlmostEqual(result.helix_angle_deg, 30.0, delta=0.1)
        self.assertEqual(len(result.flute_offsets_deg), 2)

    def test_helix_fit_recovers_exact_angle_using_y(self):
        import math
        slope = math.degrees(2 * math.tan(math.radians(30.0)) / 8.0)
        readings = [
            HelixProbeReading(flute, y, (flute - 1) * 180.0 + slope * y)
            for flute in (1, 2) for y in (0.0, 10.0, 20.0)
        ]
        result = fit_helix_probe_readings(readings, 8.0, 2)
        self.assertAlmostEqual(result.helix_angle_deg, 30.0, places=8)
        self.assertAlmostEqual(result.flute_offsets_deg[1], 180.0, places=8)

    def test_helix_fit_rejects_repeated_y_positions(self):
        readings = [HelixProbeReading(flute, 0.0, 10.0) for flute in (1, 2)]
        with self.assertRaises(ValueError):
            fit_helix_probe_readings(readings, 8.0, 2)

    def test_axis_steps_speeds_and_accelerations_match_machine_data(self):
        axes = self.config["axes"]
        for axis in ("X", "Y", "Z"):
            self.assertEqual(axes[axis]["steps_per_mm"], 640.0)
        self.assertEqual(axes["X"]["max_velocity_mm_s"], 40.0)
        self.assertEqual(axes["Y"]["max_velocity_mm_s"], 40.0)
        self.assertEqual(axes["Z"]["max_velocity_mm_s"], 20.0)
        self.assertEqual(axes["X"]["max_acceleration_mm_s2"], 200.0)
        self.assertEqual(axes["Y"]["max_acceleration_mm_s2"], 200.0)
        self.assertEqual(axes["Z"]["max_acceleration_mm_s2"], 100.0)
        self.assertEqual(axes["A"]["steps_per_revolution"], 32000)
        self.assertAlmostEqual(axes["A"]["steps_per_degree"], 32000 / 360, places=8)
        self.assertEqual(axes["A"]["max_velocity_deg_s"], 360.0)
        self.assertEqual(axes["A"]["max_acceleration_deg_s2"], 1800.0)
        self.assertEqual(axes["C"]["steps_per_revolution"], 3200)
        self.assertAlmostEqual(axes["C"]["steps_per_degree"], 3200 / 360, places=8)
        self.assertEqual(axes["C"]["max_velocity_deg_s"], 180.0)
        self.assertEqual(axes["C"]["max_acceleration_deg_s2"], 900.0)
        self.assertEqual(axes["X"]["travel_mm"], 300.0)
        self.assertEqual(axes["Y"]["travel_mm_tentative"], 250.0)
        self.assertEqual((axes["Z"]["travel_min_mm"], axes["Z"]["travel_max_mm"]), (-100.0, 100.0))

    def test_holder_dimensions_match_machine_data(self):
        holder = self.config["holder"]
        self.assertEqual(holder["stickout_from_head_mm"], 40.0)
        self.assertEqual(holder["body_diameter_mm"], 50.0)
        self.assertEqual(holder["taper_length_mm"], 15.0)
        self.assertEqual(holder["front_face_diameter_mm"], 40.0)

    def test_grinding_order_and_clearance_angles_are_configured(self):
        self.assertEqual(len(self.config["grinding_order"]), 5)
        self.assertEqual(self.config["angles"]["primary_clearance_default_deg"], 7.0)
        self.assertEqual(self.config["angles"]["primary_clearance_min_deg"], 5.0)
        self.assertEqual(self.config["angles"]["primary_clearance_max_deg"], 10.0)
        self.assertEqual(self.config["angles"]["dish_angle_deg"], 0.0)
        self.assertEqual(
            [item["name"] for item in self.config["grinding_order"]],
            [
                "Flat cut of end face",
                "Secondary clearance on each end tooth",
                "Primary clearance on each end tooth",
                "Gash between end teeth",
                "Outside of side flutes (helix)",
            ],
        )
        self.assertEqual(self.config["probes"]["probe_1"], "tool length")
        self.assertEqual(self.config["probes"]["probe_2"], "flute position and helix")
        self.assertEqual(self.config["probes"]["probe_3"], "diameter")

    def test_controller_segment_and_heartbeat_limits_match_machine_data(self):
        limits = self.config["controller_limits"]
        self.assertEqual(limits["segment_time_us"], 1000)
        self.assertEqual(limits["max_steps_per_axis_per_segment"], 50)
        self.assertEqual(limits["heartbeat_interval_ms"], 100)
        self.assertEqual(limits["queue_target_segments"], 100)
        self.assertEqual(limits["queue_dry_link_lost_ms"], 30)
        self.assertEqual(limits["outputs_link_lost_timeout_ms"], 500)

    def test_holder_clearance_below_configured_minimum_is_error(self):
        config = json.loads(json.dumps(self.config))
        config["holder"]["minimum_required_clearance_mm"] = 60.0
        report = generate_flat_cut_preview(config, stickout_mm=50.0)
        self.assertTrue(report.has_axis_errors)
        self.assertTrue(any("below configured minimum" in e for e in report.errors))


if __name__ == "__main__":
    unittest.main()
