import os
import unittest
from importlib.util import find_spec

os.environ["QT_QPA_PLATFORM"] = "offscreen"

GUI_AVAILABLE = find_spec("PySide6") is not None and find_spec("matplotlib") is not None


@unittest.skipUnless(GUI_AVAILABLE, "PySide6 and Matplotlib are required for GUI smoke tests")
class TestCNCGrinderV2GuiSmoke(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from PySide6.QtWidgets import QApplication
        from interface import MachineWindow
        cls.app = QApplication.instance() or QApplication([])
        cls.window = MachineWindow()
        cls.window.show()
        cls.app.processEvents()

    @classmethod
    def tearDownClass(cls):
        cls.window.close()
        cls.app.processEvents()

    def test_application_name_and_tabs(self):
        self.assertIn("CNC Grinder v2", self.window.windowTitle())
        self.assertEqual(self.window.tabs.count(), 4)

    def test_initial_flat_face_preview_exists(self):
        self.assertIsNotNone(self.window.report)
        self.assertGreater(len(self.window.report.points), 0)
        self.assertFalse(self.window.report.y_axis_verified)

    def test_three_wheels_and_holder_render(self):
        self.assertEqual(len(self.window.figure.axes), 1)
        self.assertGreaterEqual(len(self.window.figure.axes[0].collections), 6)

    def test_machine_data_table_contains_three_wheels(self):
        labels = [self.window.machine_table.item(row, 0).text()
                  for row in range(self.window.machine_table.rowCount())]
        self.assertIn("Flat wheel", labels)
        self.assertIn("Finish wheel", labels)
        self.assertIn("Rough wheel", labels)


if __name__ == "__main__":
    unittest.main()
