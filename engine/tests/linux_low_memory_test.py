"""Check memory limits and per-process settings without starting a game."""
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import linux_low_memory as launch


class LaunchTests(unittest.TestCase):
    def test_limit(self):
        self.assertLess(launch.HIGH, launch.MAX)
        self.assertLess(launch.MAX, 4_000_000_000)
        with TemporaryDirectory() as tmp:
            group = Path(tmp)
            for limit in ("max", "0", "4000000000", str(launch.MAX + 1)):
                (group / "memory.max").write_text(limit)
                with self.assertRaises(SystemExit):
                    launch.verify(group)
            (group / "memory.max").write_text(str(launch.MAX))
            launch.verify(group)

    def test_hardware_keeps_driver_selection(self):
        with patch.dict(os.environ, {"VK_DRIVER_FILES": "preferred"}, clear=True):
            env = launch.environment(None)
            self.assertEqual(env["VK_DRIVER_FILES"], "preferred")
            self.assertEqual(env["KLM_LOW_MEMORY"], "1")
            self.assertNotIn("KLM_LOW_MEMORY", os.environ)

    def test_software_is_scoped(self):
        with TemporaryDirectory() as tmp, patch.dict(os.environ, {"LD_LIBRARY_PATH": "/other"}, clear=True):
            folder = Path(tmp).resolve()
            with self.assertRaises(SystemExit):
                launch.environment(folder)
            for name in ("libvulkan.so.1", "libvulkan_lvp.so", "lvp_icd.json"):
                (folder / name).touch()
            manifest = folder / "lvp_icd.json"
            manifest.write_text('{"ICD":{"library_path":"/other/libvulkan_lvp.so"}}')
            with self.assertRaises(SystemExit):
                launch.environment(folder)
            manifest.write_text('{"ICD":{"library_path":"libvulkan_lvp.so"}}')
            env = launch.environment(folder)
            self.assertEqual(env["LD_LIBRARY_PATH"], f"{folder}:/other")
            self.assertEqual(env["VK_DRIVER_FILES"], str(folder / "lvp_icd.json"))
            self.assertEqual(env["KLM_BLOCK_VIEWS"], "0")
            self.assertNotIn("VK_DRIVER_FILES", os.environ)


if __name__ == "__main__":
    unittest.main()
