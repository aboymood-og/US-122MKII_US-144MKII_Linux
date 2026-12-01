import importlib.util
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]


def load(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / "src" / (name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


transport = load("us122mkii")
checks = load("test_device")


class BindingTests(unittest.TestCase):
    def setUp(self):
        self.owners = {0: transport.GENERIC, 1: transport.GENERIC}
        self.log = []

    def write(self, interface, driver, action):
        self.log.append((interface, driver, action))
        if driver == transport.GENERIC and interface == 0:
            self.owners.update(dict.fromkeys((0, 1), driver if action == "bind" else None))
        else:
            self.owners[interface] = driver if action == "bind" else None

    def activate(self, verify=lambda: None):
        transport.switch((0, 1), transport.DRIVER, verify, self.owners.get, self.write)

    def test_activate_and_repeat(self):
        self.activate()
        self.assertEqual(set(self.owners.values()), {transport.DRIVER})
        operations = len(self.log)
        self.activate()
        self.assertEqual(len(self.log), operations)

    def test_failed_verification_restores_composite(self):
        def fail():
            raise RuntimeError("MIDI missing")
        with self.assertRaisesRegex(RuntimeError, "MIDI missing"):
            self.activate(fail)
        self.assertEqual(set(self.owners.values()), {transport.GENERIC})

    def test_unknown_driver_kept(self):
        self.owners[1] = "another-driver"
        with self.assertRaises(RuntimeError):
            self.activate()
        self.assertEqual(self.log, [])


class LoopbackTests(unittest.TestCase):
    def test_expected_and_incorrect_signals(self):
        signal = checks.make_stereo(48000)[:48000 * 6]
        self.assertTrue(checks.has_stereo(signal, 48000))
        self.assertFalse(checks.has_stereo(bytes(len(signal)), 48000))
        swapped = bytearray(signal)
        for i in range(0, len(swapped), 6):
            swapped[i:i+6] = signal[i+3:i+6] + signal[i:i+3]
        self.assertFalse(checks.has_stereo(swapped, 48000))
