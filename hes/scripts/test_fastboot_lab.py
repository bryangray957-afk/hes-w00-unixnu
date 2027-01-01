import unittest
from fastboot_lab import run, EXPECTED


class Lab(unittest.TestCase):
    def simulate(self, states, mode="watch", override=None):
        self.calls = []
        self.events = []
        rows = iter(states)
        now = [0]
        def call(*args):
            self.calls.append(args)
            if args == ("devices",):
                return {"1":"id fastboot", "0":"", "x":"other fastboot",
                        "2":"id fastboot\nother fastboot"}[next(rows)]
            if args[-1] == "reboot-bootloader":
                return "OKAY"
            key = args[-1]
            return key + ": " + {**EXPECTED, **(override or {})}[key]
        def sleep(t):
            now[0] += t
        run("id", mode, call, lambda name, **kw: self.events.append(name),
            5, lambda: now[0], sleep)

    def test_watch(self):
        self.simulate("11011")
        self.assertEqual(self.events, ["verified", "offline", "fastboot_returned"])
        self.assertFalse(any("reboot-bootloader" in c for c in self.calls))

    def test_loopback(self):
        self.simulate("1011", "loopback")
        self.assertEqual(self.calls.count(("-s", "id", "reboot-bootloader")), 1)

    def test_identity(self):
        for key in EXPECTED:
            with self.assertRaises(ValueError):
                self.simulate("1", "loopback", {key:"wrong"})
            self.assertFalse(any("reboot-bootloader" in c for c in self.calls))

    def test_unstable(self):
        for states in ("0", "2", "x", "10x", "1010"):
            with self.assertRaises(ValueError):
                self.simulate(states)

    def test_timeout(self):
        for states in ("1"*25, "1"+"0"*25):
            with self.assertRaises(TimeoutError):
                self.simulate(states)


if __name__ == "__main__":
    unittest.main()
