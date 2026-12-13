import ast
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class TestInterfaceSourceContract(unittest.TestCase):
    def test_all_used_qt_widgets_are_imported(self):
        tree = ast.parse((ROOT / "interface.py").read_text(encoding="utf-8"))
        qt_widgets = set()
        for node in ast.walk(tree):
            if isinstance(node, ast.ImportFrom) and node.module == "PySide6.QtWidgets":
                qt_widgets.update(alias.name for alias in node.names)
        self.assertIn("QLineEdit", qt_widgets)
        self.assertIn("QPlainTextEdit", qt_widgets)
        self.assertIn("QAbstractItemView", qt_widgets)

    def test_application_title_uses_requested_name(self):
        source = (ROOT / "interface.py").read_text(encoding="utf-8")
        self.assertIn("CNC Grinder v2", source)
        self.assertNotIn("BILEMAK  |  CNC TOOL GRINDER", source)

    def test_flute_selector_is_not_referenced_before_creation(self):
        source = (ROOT / "interface.py").read_text(encoding="utf-8")
        build_ui = source.split("    def _build_ui(self):", 1)[1].split("    def _populate_machine_table(self):", 1)[0]
        creation = build_ui.index("self.flutes = QComboBox()")
        self.assertNotIn("self.flutes.", build_ui[:creation])
        self.assertIn("initial_flutes = int(self.config[\"tool\"][\"initial_development_flutes\"])" , build_ui[:creation])


if __name__ == "__main__":
    unittest.main()
