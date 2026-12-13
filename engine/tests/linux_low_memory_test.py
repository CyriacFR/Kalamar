"""Check memory limits and per-process settings without starting a game."""
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import linux_low_memory as launch


class LaunchTests(unittest.TestCase):
    def test_live_scope_peak_pairs_ram_and_swap(self):
        with TemporaryDirectory() as tmp:
            group = Path(tmp)
            def sample(ram, swap):
                (group / "memory.current").write_text(str(ram))
                (group / "memory.swap.current").write_text(str(swap))

            sample(300, 10)
            def wait(timeout):
                if child.wait.call_count == 1:
                    sample(220, 120)
                elif child.wait.call_count == 2:
                    sample(10, 210)
                else:
                    return -9
                raise launch.subprocess.TimeoutExpired("fixture", timeout)

            child = Mock()
            child.wait.side_effect = wait
            self.assertEqual(launch.wait_with_memory_samples(child, group), (-9, (220, 120)))
            child.wait.side_effect = None
            child.wait.return_value = 17
            (group / "memory.swap.current").unlink()
            self.assertEqual(launch.wait_with_memory_samples(child, group), (17, None))

    def test_translator_limits(self):
        with patch.dict(os.environ, {}, clear=True):
            env = launch.environment(None)
            for key in ("KLM_XLATE_PROCS", "KLM_PREWARM_XLATE", "KLM_LIB_PREBUILD_THREADS"):
                self.assertEqual(env[key], "1")
                self.assertNotIn(key, os.environ)
            os.environ["KLM_XLATE_PROCS"] = "2"
            self.assertEqual(launch.environment(None)["KLM_XLATE_PROCS"], "2")

    def test_swap_scope(self):
        normal = launch.scope_options(False)
        strict = launch.scope_options(True)
        self.assertNotIn("MemorySwapMax=0", normal)
        self.assertIn(f"MemoryHigh={launch.HIGH}", normal)
        self.assertIn(f"MemoryHigh={launch.MAX}", strict)
        self.assertNotIn(f"MemoryHigh={launch.HIGH}", strict)
        self.assertIn("MemorySwapMax=0", strict)
        for options in (normal, strict):
            self.assertIn(f"MemoryMax={launch.MAX}", options)
        with TemporaryDirectory() as tmp:
            group = Path(tmp)
            (group / "memory.max").write_text(str(launch.MAX))
            with self.assertRaises(SystemExit):
                launch.verify(group, True)
            for limit, used in [("max", "0"), ("1", "0"), ("0", "4096"), ("0", "unknown")]:
                (group / "memory.swap.max").write_text(limit)
                (group / "memory.swap.current").write_text(used)
                with self.assertRaises(SystemExit):
                    launch.verify(group, True)
            (group / "memory.swap.current").write_text("0")
            launch.verify(group, True)

    def test_handheld_is_opt_in(self):
        with patch.dict(os.environ, {"KLM_OPERATION_MODE": "docked", "KLM_FULLSCREEN": "1"}, clear=True):
            env = launch.environment(None, True)
            self.assertEqual(env["KLM_OPERATION_MODE"], "handheld")
            self.assertEqual(env["KLM_WINDOW_SIZE"], "1280x720")
            self.assertEqual(env["KLM_FULLSCREEN"], "0")
            self.assertEqual(launch.environment(None)["KLM_OPERATION_MODE"], "docked")
            self.assertEqual(os.environ["KLM_FULLSCREEN"], "1")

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

    def test_invalid_mesa_directory(self):
        with TemporaryDirectory() as tmp:
            with self.assertRaisesRegex(SystemExit, "Missing private Mesa file"):
                launch.environment(Path(tmp))

    def test_software_is_scoped(self):
        with TemporaryDirectory() as tmp, patch.dict(os.environ, {"LD_LIBRARY_PATH": "/other"}, clear=True):
            folder = Path(tmp).resolve()
            for name in ("libvulkan.so.1", "libvulkan_lvp.so", "lvp_icd.json"):
                (folder / name).touch()
            manifest = folder / "lvp_icd.json"
            manifest.write_text('{"ICD":{"library_path":"/other/libvulkan_lvp.so"}}')
            if sys.platform == "win32":
                with self.assertRaisesRegex(SystemExit, "path-list separators"):
                    launch.environment(folder)
            # A Windows drive letter is invalid in a Linux library path list.
            # Exercise the manifest and environment using a relative path on Windows.
            from contextlib import chdir, nullcontext
            relative = sys.platform == "win32"
            with chdir(folder.parent) if relative else nullcontext():
                test_path = Path(folder.name) if relative else folder
                with patch.object(Path, "resolve", return_value=test_path) if relative else nullcontext():
                    with self.assertRaisesRegex(SystemExit, "Expected the Mesa manifest"):
                        launch.environment(test_path)
                    manifest.write_text('{"ICD":{"library_path":"libvulkan_lvp.so"}}')
                    env = launch.environment(test_path)
                    self.assertEqual(env["LD_LIBRARY_PATH"], f"{test_path}:/other")
                    self.assertEqual(env["VK_DRIVER_FILES"], str(test_path / "lvp_icd.json"))
                    self.assertEqual(env["KLM_BLOCK_VIEWS"], "0")
                    self.assertNotIn("VK_DRIVER_FILES", os.environ)


if __name__ == "__main__":
    unittest.main()
