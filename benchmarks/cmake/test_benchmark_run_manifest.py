import importlib.util
import tempfile
import unittest
from pathlib import Path
from unittest import mock


SCRIPT = Path(__file__).with_name("benchmark_run_manifest.py")
SPEC = importlib.util.spec_from_file_location("benchmark_run_manifest", SCRIPT)
MODULE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)


class BenchmarkLeaseRecoveryTest(unittest.TestCase):
    def test_recover_stale_lease_when_owner_pid_is_gone(self):
        with tempfile.TemporaryDirectory() as directory:
            lease = Path(directory) / "current.lease"
            lease.mkdir()
            MODULE.write_json(
                lease / "owner", {"ctest_pid": 424242, "run_id": "dead"})
            with mock.patch.object(
                    MODULE, "process_is_running", return_value=False):
                self.assertTrue(MODULE.recover_stale_lease(lease))
            self.assertFalse(lease.exists())
            self.assertTrue(
                list(Path(directory).glob("current.lease.stale-*")))

    def test_preserve_lease_when_owner_pid_is_alive(self):
        with tempfile.TemporaryDirectory() as directory:
            lease = Path(directory) / "current.lease"
            lease.mkdir()
            MODULE.write_json(
                lease / "owner", {"ctest_pid": 1234, "run_id": "active"})
            with mock.patch.object(
                    MODULE, "process_is_running", return_value=True):
                self.assertFalse(MODULE.recover_stale_lease(lease))
            self.assertTrue(lease.exists())

    def test_preserve_unverifiable_lease(self):
        with tempfile.TemporaryDirectory() as directory:
            lease = Path(directory) / "current.lease"
            lease.mkdir()
            self.assertFalse(MODULE.recover_stale_lease(lease))
            self.assertTrue(lease.exists())


if __name__ == "__main__":
    unittest.main()
